using System;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace Keel.Manager
{
    /// <summary>
    /// Everything that goes online, and nothing else in this program does. Callers ask Options.Online first.
    /// Contacted are api.github.com (which releases are there) and, on a click, the download servers of GitHub.
    ///
    /// Nexus Mods is only linked to: a program needs an application id from them before it may use their API. With one, a second
    /// class like this could answer Latest() for sources with the site "nexus", and UpdateSource.CanCheck say so.
    /// </summary>
    public sealed class Web : IDisposable
    {
        public const long LargestArchive = 1L << 30;
        const int LargestList = 8 << 20, LargestSums = 1 << 20;
        static readonly TimeSpan Fresh = TimeSpan.FromDays(1), JustAsked = TimeSpan.FromMinutes(5), Silence = TimeSpan.FromSeconds(30);

        readonly HttpClient http;
        readonly string cache;

        public Web(string cache, string version, HttpMessageHandler? handler = null)
        {
            this.cache = cache;
            http = new HttpClient(handler ?? new HttpClientHandler { AllowAutoRedirect = false, UseCookies = false }) { Timeout = Timeout.InfiniteTimeSpan };
            http.DefaultRequestHeaders.UserAgent.ParseAdd("KeelManager/" + version);
        }
        public void Dispose() => http.Dispose();

        /// <summary>The newest release above the installed version, or null. Asks a repository at most once a day, or every five minutes on request.</summary>
        public async Task<Release?> Latest(UpdateSource source, string id, string installed, bool now, CancellationToken stop = default)
        {
            var file = Path.Combine(cache, source.Id.Replace('/', '+').ToLowerInvariant() + ".json");
            if (Age(file) is TimeSpan age && age < (now ? JustAsked : Fresh))
                try
                {
                    return Release.Newest(Json.Parse(File.ReadAllText(file)), id, installed);
                }
                catch (Exception e) when (e is FormatException || e is IOException)
                {
                    // ask again
                }
            var text = await Text("https://api.github.com/repos/" + source.Id + "/releases?per_page=30", LargestList, source.Id, stop);
            Json j;
            try
            {
                j = Json.Parse(text);
            }
            catch (FormatException e)
            {
                throw new KeelException("GitHub gave an answer that could not be read. Try again later.", e);
            }
            try
            {
                Directory.CreateDirectory(cache);
                File.WriteAllText(file, text);
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException)
            {
                // then it is asked again next time
            }
            return Release.Newest(j, id, installed);
        }

        /// <summary>When GitHub was last asked, for the updates page.</summary>
        public DateTime? LastAsked()
        {
            try
            {
                return Directory.Exists(cache) ? Directory.GetFiles(cache, "*.json").Select(File.GetLastWriteTime).OrderByDescending(t => t).Cast<DateTime?>().FirstOrDefault() : null;
            }
            catch (IOException)
            {
                return null;
            }
        }

        static TimeSpan? Age(string file)
        {
            if (!File.Exists(file)) return null;
            var t = DateTime.UtcNow - File.GetLastWriteTimeUtc(file);
            return t < TimeSpan.Zero ? null : t; // the clock was set back
        }

        /// <summary>Loads the archive of a release into the folder and checks it. Returns the file.</summary>
        public async Task<string> Download(Release r, string folder, IProgress<double>? progress = null, CancellationToken stop = default)
        {
            var a = r.Archive ?? throw new KeelException("This release has no archive that can be installed from here. Open its page instead.");
            if (a.Size > LargestArchive) throw new KeelException("The archive is larger than 1 GB. Open the release page and install it by hand.");
            string? sum = null;
            if (r.Sums != null)
                sum = Release.SumOf(await Text(r.Sums.Url, LargestSums, a.Name, stop), a.Name)
                      ?? throw new KeelException($"The release has a list of checksums, but {a.Name} is not in it. Nothing was installed; tell the author.");

            Directory.CreateDirectory(folder);
            var file = Path.Combine(folder, string.Concat(a.Name.Select(c => Path.GetInvalidFileNameChars().Contains(c) ? '_' : c)));
            try
            {
                string got;
                using (var hash = SHA256.Create())
                {
                    using (var to = new CryptoStream(File.Create(file), hash, CryptoStreamMode.Write)) await Get(a.Url, to, LargestArchive, a.Size, a.Name, progress, stop);
                    got = string.Concat(hash.Hash.Select(b => b.ToString("x2")));
                }
                if (sum != null && got != sum || a.Sha256.Length > 0 && !got.Equals(a.Sha256, StringComparison.OrdinalIgnoreCase))
                    throw new KeelException($"The checksum of {a.Name} is not the one the release gives. The file was deleted and nothing was installed. Try again; if it stays like this, tell the author.");
                return file;
            }
            catch
            {
                File.Delete(file);
                throw;
            }
        }

        async Task<string> Text(string url, int limit, string what, CancellationToken stop)
        {
            using var m = new MemoryStream();
            await Get(url, m, limit, 0, what, null, stop);
            return Encoding.UTF8.GetString(m.ToArray());
        }

        async Task Get(string url, Stream to, long limit, long expected, string what, IProgress<double>? progress, CancellationToken stop)
        {
            // Cancelled when nothing arrives for a while; every piece that comes starts the time again.
            using var idle = CancellationTokenSource.CreateLinkedTokenSource(stop);
            idle.CancelAfter(Silence);
            try
            {
                using var answer = await Follow(new Uri(url), idle.Token);
                Judge(answer, what);
                if (answer.Content.Headers.ContentLength > limit) throw new KeelException($"{what} is larger than allowed. Nothing was installed.");
                using var close = idle.Token.Register(answer.Dispose); // reading does not look at the token by itself
                using var from = await answer.Content.ReadAsStreamAsync();
                var piece = new byte[1 << 16];
                long all = 0;
                for (int n; (n = await from.ReadAsync(piece, 0, piece.Length, idle.Token)) > 0;)
                {
                    if ((all += n) > limit) throw new KeelException($"{what} is larger than allowed. Nothing was installed.");
                    await to.WriteAsync(piece, 0, n, idle.Token);
                    idle.CancelAfter(Silence);
                    if (expected > 0) progress?.Report(Math.Min(1, (double)all / expected));
                }
            }
            catch (Exception e) when (!(e is KeelException) && idle.IsCancellationRequested)
            {
                if (stop.IsCancellationRequested) throw new OperationCanceledException(stop);
                throw new KeelException("GitHub did not answer in time. Check your connection and try again.", e);
            }
            catch (HttpRequestException e)
            {
                throw new KeelException("GitHub could not be reached. Check your connection and try again.", e);
            }
        }

        async Task<HttpResponseMessage> Follow(Uri url, CancellationToken stop)
        {
            for (int i = 0; i < 6; ++i)
            {
                if (!Allowed(url)) throw new KeelException($"The download leads to {url.Host}, which is not GitHub. Nothing was installed.");
                using var ask = new HttpRequestMessage(HttpMethod.Get, url);
                if (url.Host == "api.github.com") ask.Headers.Accept.ParseAdd("application/vnd.github+json");
                var answer = await http.SendAsync(ask, HttpCompletionOption.ResponseHeadersRead, stop);
                if ((int)answer.StatusCode < 300 || (int)answer.StatusCode > 399 || answer.Headers.Location == null) return answer;
                url = new Uri(url, answer.Headers.Location);
                answer.Dispose();
            }
            throw new KeelException("The download was sent from one address to the next without end. Try again later.");
        }

        /// <summary>https to GitHub only, also after a redirect.</summary>
        public static bool Allowed(Uri u) => u.Scheme == Uri.UriSchemeHttps && u.IsDefaultPort && u.UserInfo.Length == 0
            && (u.Host == "github.com" || u.Host == "api.github.com" || u.Host.EndsWith(".githubusercontent.com", StringComparison.Ordinal));

        static void Judge(HttpResponseMessage a, string what)
        {
            if (a.IsSuccessStatusCode) return;
            if (a.StatusCode == HttpStatusCode.NotFound) throw new KeelException($"GitHub has nothing under {what}. It may have moved or been deleted.");
            if (a.StatusCode == HttpStatusCode.Forbidden || (int)a.StatusCode == 429)
            {
                var when = "in an hour";
                if (a.Headers.TryGetValues("X-RateLimit-Reset", out var v) && long.TryParse(v.First(), out var s) && s > 0 && s < 1L << 33)
                    when = "after " + DateTimeOffset.FromUnixTimeSeconds(s).ToLocalTime().ToString("HH:mm");
                throw new KeelException($"GitHub answers only a limited number of questions per hour from one address. Try again {when}.");
            }
            throw new KeelException($"GitHub answered with error {(int)a.StatusCode}. Try again later.");
        }
    }
}
