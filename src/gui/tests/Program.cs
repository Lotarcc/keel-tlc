using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace Keel.Manager.Tests
{
    static class Program
    {
        static int failed, passed;

        static void Is<T>(T got, T want, string what)
        {
            if (EqualityComparer<T>.Default.Equals(got, want))
            {
                ++passed;
                return;
            }
            ++failed;
            Console.WriteLine($"FAILED {what}: got '{got}', expected '{want}'");
        }
        static void Yes(bool b, string what) => Is(b, true, what);
        static string Fails(Action a)
        {
            try
            {
                a();
                return "";
            }
            catch (KeelException e)
            {
                return e.Message;
            }
        }
        static string Fails(Func<Task> a) => Fails(() => a().GetAwaiter().GetResult());

        static int Main()
        {
            var temp = Path.Combine(Path.GetTempPath(), "keel-manager-tests-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(temp);
            try
            {
                Reading();
                Versions();
                Sources();
                Picking();
                Online(temp).GetAwaiter().GetResult();
                SettingValues();
                Remembering(temp);
                Archives(temp);
                KeelInstall(temp);
            }
            finally
            {
                Directory.Delete(temp, true);
            }
            Console.WriteLine($"{passed} passed, {failed} failed");
            return failed == 0 ? 0 : 1;
        }

        static void Reading()
        {
            var l = Listing.Read(Keelctl.Read(@"{""ok"":true,""root"":""C:\\G\\keel"",""keel"":""0.9.0"",""running"":true,""safe_mode"":false,""mods"":[
                {""id"":""A"",""name"":""Älpha \u2014 one"",""enabled"":true,""state"":""running"",""code"":true,""settings"":3,""requires"":[""B >= 1.2""],""needed_by"":[],""size"":5000000000},
                {""id"":""B"",""enabled"":false,""state"":""off"",""script"":true,""paks"":true,""surprise"":{""x"":[1,2]}},{}]}"));
            Is(l.Mods.Count, 2, "a mod without an id is left out");
            Is(l.Mods[0].Name, "Älpha — one", "text outside ASCII");
            Is(l.Mods[0].Size, 5000000000L, "large numbers");
            Is(l.Mods[0].Requires.Single(), "B >= 1.2", "lists");
            Is(l.Mods[1].Name, "B", "the id stands in for a missing name");
            Yes(l.Mods[1].Script && l.Mods[1].Content && !l.Mods[1].Code, "kinds of mods");
            Is(l.Root, @"C:\G\keel", "paths");
            Is(Fails(() => Keelctl.Read(@"{""ok"":false,""error"":""There is no mod called X.""}")), "There is no mod called X.", "errors come through");
            Is(Fails(() => Keelctl.Read("", "boom\r\n")), "boom", "no JSON: what the program said");
            Yes(Fails(() => Keelctl.Read("oops")).Contains("no usable answer"), "no JSON and nothing said");
            Yes(Fails(() => Keelctl.Read("[1]")).Length > 0, "an answer without ok");

            var s = Json.Parse(@"{""key"":""a.b"",""type"":""number"",""value"":""0.5"",""default"":2,""min"":0.5,""max"":3}");
            var v = Setting.Read(s);
            Yes(v.Kind == Kind.Number && v.Value == "0.5" && v.Default == "2" && v.HasRange && v.Name == "a.b", "a setting");
            Is(Setting.Read(Json.Parse(@"{""key"":""x"",""type"":""later""}")).Kind, Kind.Text, "an unknown type is shown as text");
            var i = Installed.Read(Json.Parse(@"{""id"":""A"",""name"":""Alpha"",""version"":""1.1"",""previous"":""1.0"",""warnings"":[""Careful.""]}"));
            Is(i.Single().ToString(), "Alpha was updated from 1.0 to 1.1.\nCareful.", "an update");
            i = Installed.Read(Json.Parse(@"{""id"":""A"",""mods"":[{""id"":""A"",""version"":""1""},{""id"":""B"",""previous"":""unknown""}]}"));
            Is(string.Join(" ", i), "A 1 is installed. B is installed.", "several mods in one archive");
            Is(Words.Sentence("needs Rope >= 1.2, which is not installed"), "Needs Rope >= 1.2, which is not installed.", "problems as sentences");
            Is(Words.Sentence("main.lua:3: no such thing"), "main.lua:3: no such thing.", "file names stay as they are");
            Is(Words.Sentence("It crashed (twice)."), "It crashed (twice).", "sentences stay as they are");
            var several = "";
            var refused = new List<ModWithProgram>();
            try
            {
                Keelctl.Read(@"{""ok"":false,""error"":""There is a DLL."",""needs_consent"":true,""programs"":[{""id"":""A"",""name"":""Alpha"",""version"":""1"",""files"":[""A.dll"",""lib\\b.dll""]},{""id"":""B"",""name"":"""",""files"":[""B.dll""]}]}");
            }
            catch (KeelException e)
            {
                several = string.Join(", ", e.Programs);
                refused.AddRange(e.Programs);
                Is(e.Mods.Count, 0, "a question about programs is not one about several mods");
            }
            Is(several, @"Alpha (A.dll, lib\b.dll), B (B.dll)", "mods with programs, for the question");
            Is(string.Join(" ", refused.Select(p => p.Id)), "A B", "and their ids");
            // keelctl takes everything behind -- as plain words, so its options must stand before it
            Is(Keelctl.Line(@"D:\My games\Voyage", Keelctl.SetWords("Crane", "a.b", "--fast one")), "--json --game \"D:\\My games\\Voyage\" settings Crane -- a.b \"--fast one\"", "the command that stores a setting");
            Is(Keelctl.Line("", "list"), "--json list", "a command without a chosen game");
            Is(Keelctl.Quote("a b"), "\"a b\"", "quoting a space");
            Is(Keelctl.Quote(@"C:\x y\"), "\"C:\\x y\\\\\"", "quoting a slash at the end");
            Is(Keelctl.Quote("say \"hi\""), "\"say \\\"hi\\\"\"", "quoting quotes");
            Is(Keelctl.Quote(""), "\"\"", "quoting nothing");
        }

        static void Versions()
        {
            var order = new[] { "0.9", "1.0.0-alpha", "1.0.0-alpha.1", "1.0.0-alpha.beta", "1.0.0-beta.2", "1.0.0-beta.11", "1.0.0-rc.1", "1.0.0", "1.2", "1.10.0", "2" };
            for (int i = 0; i + 1 < order.Length; ++i)
                Yes(SemVersion.Parse(order[i])!.CompareTo(SemVersion.Parse(order[i + 1])) < 0 && SemVersion.Parse(order[i + 1])!.CompareTo(SemVersion.Parse(order[i])) > 0, order[i] + " < " + order[i + 1]);
            Is(SemVersion.Parse("v1.2+build")!.CompareTo(SemVersion.Parse("1.2.0")), 0, "v and +build do not count");
            foreach (var bad in new[] { "", "x", "1.2.3.4", "1..2", "1.2-", "-1", "1. 2" }) Yes(SemVersion.Parse(bad) == null, "not a version: " + bad);
            Is(SemVersion.Parse("1.2-beta")!.ToString(), "1.2.0-beta", "written out");
        }

        static void Sources()
        {
            Is(UpdateSource.Parse("github:some-one/My.Mod")?.Page, "https://github.com/some-one/My.Mod/releases", "GitHub");
            Is(UpdateSource.Parse(" Nexus: 12 ")?.Page, "https://www.nexusmods.com/thelastcaretaker/mods/12", "Nexus Mods");
            Yes(UpdateSource.Parse("nexus:12")!.CanCheck == false, "Nexus Mods is only linked to");
            foreach (var bad in new[] { "", "github:", "github:a", "github:a/b/c", "github:a/..", "github:a/b?x=1", "github:a b/c", "nexus:../1", "https://github.com/a/b", "ftp:a/b" })
                Yes(UpdateSource.Parse(bad) == null, "not a source: " + bad);
            Is(Links.Safe("https://example.com/x"), "https://example.com/x", "a web address");
            foreach (var bad in new[] { "", "file:///C:/Windows/notepad.exe", "C:\\x.exe", "javascript:alert(1)", "example.com", "steam://run/1" })
                Yes(Links.Safe(bad) == null, "not opened: " + bad);
        }

        static string Rel(string tag, bool pre = false, bool draft = false, params string[] assets) => $@"{{""tag_name"":""{tag}"",""prerelease"":{(pre ? "true" : "false")},
            ""draft"":{(draft ? "true" : "false")},""html_url"":""https://github.com/a/b/releases/tag/{tag}"",""body"":""notes"",""published_at"":""2026-01-02T03:04:05Z"",
            ""assets"":[{string.Join(",", assets.Select(a => $@"{{""name"":""{a}"",""size"":4,""browser_download_url"":""https://github.com/a/b/releases/download/{tag}/{a}""}}"))}]}}";
        static Release? New(string installed, string id, params string[] r) => Release.Newest(Json.Parse("[" + string.Join(",", r) + "]"), id, installed);

        static void Picking()
        {
            Is(New("1.0", "M", Rel("v1.0.1"), Rel("v1.2.0"), Rel("v1.1.0"))?.Version, "1.2.0", "the highest, not the first");
            Yes(New("1.2.0", "M", Rel("v1.2"), Rel("v1.1")) == null, "nothing newer");
            Yes(New("1.0", "M", Rel("v2", draft: true)) == null, "drafts");
            Is(New("1.0", "M", Rel("v2", pre: true), Rel("v1.1"))?.Version, "1.1.0", "previews are not offered");
            Is(New("1.0-beta.1", "M", Rel("v1.0-beta.2"), Rel("v0.9"))?.Version, "1.0.0-beta.2", "except to who has one");
            Is(New("0.1", "M", Rel("v0.2", pre: true))?.Version, "0.2.0", "or if there is nothing else");
            Is(New("", "M", Rel("v1"))?.Version, "1.0.0", "an installed mod without a version");
            Is(New("1.0", "MyMod", Rel("Other-9.0"), Rel("my-mod-v1.5"))?.Version, "1.5.0", "several mods in one repository");
            Yes(New("1.0", "M", Rel("nightly"), Rel("build-of-today")) == null, "tags without a version");

            string? File(params string[] a) => New("1", "DockCrane", Rel("v2", false, false, a))?.Archive?.Name;
            Is(File("DockCrane-2.0.zip", "SHA256SUMS", "x.7z"), "DockCrane-2.0.zip", "the one archive");
            Is(File("DockCrane.zip", "DockCrane-src.zip", "symbols.zip"), "DockCrane.zip", "not the sources");
            Is(File("Dock-Crane-2.zip", "Bonus.zip"), "Dock-Crane-2.zip", "the one with the mod's name");
            Is(File("one.zip", "two.zip"), null, "unclear: none");
            Is(New("0.9", "Keel", Rel("v1", false, false, "Keel-1.0.0.zip", "KeelManager-1.0.0.zip", "Keel-Manager-1.zip", "Keel-SDK-1.0.0.zip"))?.Archive?.Name, "Keel-1.0.0.zip", "Keel next to its manager");
            Is(File("DockCrane-a.zip", "DockCrane-b.zip"), null, "two that fit: none");
            Is(New("0.9", "Keel", Rel("v1", false, false, "Keel-1.0.0.zip", "Keel-Manager-1.0.0.zip", "Keel-SDK-1.0.0.zip"))?.Archive?.Name, "Keel-1.0.0.zip", "Keel itself");
            Yes(New("1", "M", Rel("v2", false, false, "M.zip", "SHA256SUMS"))!.Sums != null, "checksums");

            Is(Release.Plain("## New\r\n- **Fast** `crane` *and* snake_case_name _or_ 2 * 3 * 4 [link](https://x)\n\n\n\n<!-- a\nb -->* two"), "New\n• Fast crane and snake_case_name or 2 * 3 * 4 link\n\n• two", "notes without Markdown");
            var h = new string('a', 64);
            Is(Release.SumOf($"{new string('b', 64)}  other.zip\n{h.ToUpperInvariant()} *a.zip\r\n", "a.zip"), h, "SHA256SUMS");
            Is(Release.SumOf("junk\n" + h + "  aa.zip", "a.zip"), null, "SHA256SUMS without the file");
        }

        sealed class Server : HttpMessageHandler
        {
            public readonly Dictionary<string, Func<HttpResponseMessage>> Pages = new Dictionary<string, Func<HttpResponseMessage>>();
            public readonly List<string> Asked = new List<string>();
            public string Agent = "";
            protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage r, CancellationToken stop)
            {
                Asked.Add(r.RequestUri.AbsoluteUri);
                Agent = r.Headers.UserAgent.ToString();
                return Task.FromResult(Pages.TryGetValue(r.RequestUri.AbsoluteUri, out var p) ? p() : new HttpResponseMessage(HttpStatusCode.NotFound));
            }
        }
        static Func<HttpResponseMessage> Page(byte[] b) => () => new HttpResponseMessage { Content = new ByteArrayContent(b) };
        static Func<HttpResponseMessage> Page(string s) => Page(Encoding.UTF8.GetBytes(s));
        static Func<HttpResponseMessage> Go(string to) => () => new HttpResponseMessage(HttpStatusCode.Found) { Headers = { Location = new Uri(to) } };

        static async Task Online(string temp)
        {
            var server = new Server();
            var cache = Path.Combine(temp, "cache");
            using var web = new Web(cache, "0.9.0", server);
            const string list = "https://api.github.com/repos/a/b/releases?per_page=30", file = "https://github.com/a/b/releases/download/v2/M.zip",
                sums = "https://github.com/a/b/releases/download/v2/SHA256SUMS", cdn = "https://release-assets.githubusercontent.com/x";
            var zip = new byte[] { 1, 2, 3, 4 };
            string sha;
            using (var h = SHA256.Create()) sha = string.Concat(h.ComputeHash(zip).Select(b => b.ToString("x2")));
            var source = UpdateSource.Parse("github:a/b")!;
            server.Pages[list] = Page("[" + Rel("v2", false, false, "M.zip", "SHA256SUMS") + "]");
            var r = await web.Latest(source, "M", "1.0", false);
            Is(r?.Version, "2.0.0", "asks GitHub");
            Is(server.Agent, "KeelManager/0.9.0", "with a neutral name");
            await web.Latest(source, "M", "1.0", true);
            Is(server.Asked.Count, 1, "not again within a day");
            Yes(web.LastAsked() != null, "knows when");
            var cached = Directory.GetFiles(cache).Single();
            File.SetLastWriteTimeUtc(cached, DateTime.UtcNow.AddHours(-2));
            await web.Latest(source, "M", "1.0", false);
            Is(server.Asked.Count, 1, "after two hours still not by itself");
            await web.Latest(source, "M", "1.0", true);
            Is(server.Asked.Count, 2, "but on request");
            File.SetLastWriteTimeUtc(cached, DateTime.UtcNow.AddDays(-2));
            await web.Latest(source, "M", "1.0", false);
            Is(server.Asked.Count, 3, "and after a day");
            File.WriteAllText(cached, "{ broken");
            Is((await web.Latest(source, "M", "1.0", false))?.Version, "2.0.0", "a damaged cache is asked for again");

            var to = Path.Combine(temp, "down");
            server.Pages[file] = Go(cdn);
            server.Pages[cdn] = Page(zip);
            server.Pages[sums] = Page(sha + "  M.zip\n");
            var got = await web.Download(r!, to);
            Yes(File.ReadAllBytes(got).SequenceEqual(zip), "downloads over a redirect");
            File.Delete(got);
            server.Pages[sums] = Page(new string('0', 64) + "  M.zip\n");
            Yes(Fails(() => web.Download(r!, to)).Contains("checksum"), "a wrong checksum");
            Is(Directory.GetFiles(to).Length, 0, "leaves nothing behind");
            server.Pages[sums] = Page(sha + "  other.zip\n");
            Yes(Fails(() => web.Download(r!, to)).Contains("not in it"), "a file missing in the checksums");
            var plain = r! with { Sums = null };
            Yes(Fails(() => web.Download(plain with { Archive = r.Archive! with { Sha256 = new string('1', 64) } }, to)).Contains("checksum"), "the digest GitHub gives");
            server.Pages[file] = Go("http://release-assets.githubusercontent.com/x");
            Yes(Fails(() => web.Download(plain, to)).Contains("not GitHub"), "no way back to http");
            server.Pages[file] = Go("https://example.com/x");
            Yes(Fails(() => web.Download(plain, to)).Contains("example.com"), "nor to somebody else");
            server.Pages[file] = Go(file);
            Yes(Fails(() => web.Download(plain, to)).Contains("without end"), "a circle");
            Yes(Fails(() => web.Download(plain with { Archive = r.Archive! with { Size = Web.LargestArchive + 1 } }, to)).Contains("1 GB"), "too large");
            Yes(Fails(() => web.Latest(UpdateSource.Parse("github:no/thing")!, "M", "1", false)).Contains("nothing under no/thing"), "a repository that is gone");
            server.Pages[list] = () => new HttpResponseMessage(HttpStatusCode.Forbidden);
            Yes(Fails(() => web.Latest(source, "M", "1", true)) == "" && server.Asked.Last() != list, "fresh answers are not asked for twice");
            File.Delete(cached);
            Yes(Fails(() => web.Latest(source, "M", "1", true)).Contains("in an hour"), "too many questions");
        }

        static void SettingValues()
        {
            Setting S(Kind k, double min = 0, double max = 0, double step = 0) => new Setting("k", k, "", "", "k", "", "", min, max, step, new string[0], false);
            var n = S(Kind.Number, 100, 2000, 50);
            Is(Values.Fit(n, 640), 650.0, "the nearest step");
            Is(Values.Fit(n, 9999), 2000.0, "the upper limit");
            Is(Values.Fit(n, -5), 100.0, "the lower limit");
            Is(Values.Number(Values.Fit(S(Kind.Number, 0, 1, 0.1), 0.30000000000000004)), "0.3", "without rounding dust");
            Is(Values.Fit(S(Kind.Number, 0, 10, 4), 10), 8.0, "steps that do not reach the limit");
            Is(Values.Fit(S(Kind.Number), 1.234), 1.234, "without limits");
            Yes(Values.TryNumber("0,5", out var d) && d == 0.5 && !Values.TryNumber("1e999", out _) && !Values.TryNumber("fast", out _), "numbers as typed");
            Is(Values.Color("ffaa00"), "#FFAA00", "colours");
            Is(Values.Color("#ffaa0080"), "#FFAA0080", "colours with transparency");
            Yes(Values.Color("#fa0") == null && Values.Color("red") == null, "not colours");
            Yes(Values.Same(n, "600", "600.0") && !Values.Same(n, "600", "650") && Values.Same(S(Kind.Color), "ffaa00", "#FFAA00") && !Values.Same(S(Kind.Text), "a", "A"), "the same value");
            Is(Keys.Name(0x20), "SpaceBar", "space");
            Is(Keys.Name('E'), "E", "letters");
            Is(Keys.Name('3'), "Three", "digits");
            Is(Keys.Name(0x74), "F5", "function keys");
            Is(Keys.Name(0x65), "NumPadFive", "number pad");
            Yes(Keys.Name(0x5B) == null, "the Windows key has no name");
            Is(Keys.Show("LeftMouseButton"), "Left mouse button", "names to read");
            Is(Keys.Show("F5") + Keys.Show("E") + Keys.Show("Three"), "F5E3", "short names");
            var now = new DateTime(2026, 12, 23, 12, 0, 0);
            Is(Values.Ago(Values.Time("2026-12-23T09:05:00")!.Value, now), "Today, 9:05", "today");
            Is(Values.Ago(Values.Time("2026-12-22 23:59:00")!.Value, now), "Yesterday, 23:59", "yesterday");
            Is(Values.Ago(new DateTime(2025, 3, 4, 5, 6, 0), now), "4 March 2025, 5:06", "last year");
            Is(Values.Size(1) + "|" + Values.Size(3 << 20) + "|" + Values.Size(3L << 30), "1 KB|3.0 MB|3.0 GB", "sizes");
        }

        static void Remembering(string temp)
        {
            var f = Path.Combine(temp, "options");
            var o = new Options(f);
            Yes(!o.Online && o.Game == "", "offline until allowed");
            o.Online = true;
            o.Game = @"D:\Spiele\Größe\Voyage";
            o.Save();
            var p = new Options(f);
            Yes(p.Online && p.Game == o.Game, "remembered");
            File.WriteAllText(Path.Combine(f, "manager.ini"), "nonsense\nonline = yes please\n[x\n");
            Yes(!new Options(f).Online, "a damaged file means offline");
        }

        static string Zip(string temp, string name, params string[] entries)
        {
            var f = Path.Combine(temp, name);
            using var z = ZipFile.Open(f, ZipArchiveMode.Create);
            foreach (var e in entries)
            {
                using var w = new StreamWriter(z.CreateEntry(e).Open());
                w.Write("new " + e);
            }
            return f;
        }

        static void Archives(string temp)
        {
            const string at = "Voyage/Binaries/Win64/";
            Yes(KeelDownload.Look(Zip(temp, "code.zip", at + "keel/mods/M/mod.ini", at + "keel/mods/M/M.DLL")) == null, "a mod is no Keel download");
            File.WriteAllText(Path.Combine(temp, "bad.zip"), "no archive");
            Yes(KeelDownload.Look(Path.Combine(temp, "bad.zip")) == null, "nor is a damaged file");
            Yes(KeelDownload.Look(temp) == null, "nor a folder");
            var k = KeelDownload.Look(Zip(temp, "pack.zip", at + "dsound.dll", at + "keel/keel.dll", at + "keel/mods/README.txt", at + "keel/mods/A/mod.ini", at + "keel/mods/A/x/y.txt", at + @"keel\mods\B\main.lua"));
            Is(k == null ? "none" : string.Join(" ", k.Mods), "A B", "the mods that come with a Keel download");
            Is(k!.Version, "", "a keel.dll without a version");
            Yes((k with { Version = "0.9.0" }).Compared("0.10.0").Contains("older"), "an older Keel");
            Yes(!(k with { Version = "0.10.0" }).Compared("0.9.0").Contains("older"), "a newer Keel");
            var own = typeof(Program).Assembly.Location;
            var real = Path.Combine(temp, "real.zip");
            using (var z = ZipFile.Open(real, ZipArchiveMode.Create))
            {
                z.CreateEntryFromFile(own, "dsound.dll");
                z.CreateEntryFromFile(own, "keel/keel.dll");
            }
            Is(KeelDownload.Look(real)?.Version, System.Diagnostics.FileVersionInfo.GetVersionInfo(own).ProductVersion, "the version of a Keel download");
        }

        static void KeelInstall(string temp)
        {
            var game = Path.Combine(temp, "lib", "steamapps", "common", "Voyage");
            var bin = Path.Combine(game, "Voyage", "Binaries", "Win64");
            Directory.CreateDirectory(bin);
            Yes(GamePlace.From(game) == null, "a folder without the game's exe");
            File.WriteAllText(Path.Combine(bin, "KeelTest-Win64-Shipping.exe"), "");
            foreach (var near in new[] { game, bin, Path.Combine(game, "Voyage"), Path.Combine(temp, "lib"), Path.Combine(temp, "lib", "steamapps") })
                Is(GamePlace.From(near), game, "the game from " + near.Substring(temp.Length));

            string All() => string.Join("|", Directory.GetFiles(bin, "*", SearchOption.AllDirectories).Select(f => f.Substring(bin.Length + 1)).OrderBy(f => f, StringComparer.Ordinal));
            const string at = "Voyage/Binaries/Win64/";
            var zip = Zip(temp, "keel.zip", at + "dsound.dll", at + "keel/keel.dll", at + "keel/keel.ini", at + "keel/mods/Extra/mod.ini", at + "keel/state/x.ini", at + "../../evil.dll", at + "keel/../evil.dll", at + "keel/a:b", "README.txt");
            Is(KeelDownload.Look(zip)?.Mods.Single(), "Extra", "a Keel download");
            KeelZip.Install(zip, game);
            Is(All(), @"KeelTest-Win64-Shipping.exe|dsound.dll|keel\keel.dll|keel\keel.ini", "only Keel's own files, inside the folder");
            Yes(Directory.Exists(Path.Combine(bin, "keel", "mods")), "a folder for mods");

            // dsound.dll of the test is no real one, so it counts as somebody else's.
            File.WriteAllText(Path.Combine(bin, "keel", "keel.dll"), "old");
            Yes(Fails(() => KeelZip.Install(zip, game)).Contains("another program"), "a dsound.dll of another program");
            Is(File.ReadAllText(Path.Combine(bin, "keel", "keel.dll")), "old", "stays untouched");
            File.Delete(Path.Combine(bin, "dsound.dll"));
            File.WriteAllText(Path.Combine(bin, "keel", "keel.ini"), "mine");
            using (File.Open(Path.Combine(bin, "keel", "keel.dll"), FileMode.Open, FileAccess.Read, FileShare.Read))
                Yes(Fails(() => KeelZip.Install(zip, game)).Contains("nothing was changed"), "a file in use");
            Is(All(), @"KeelTest-Win64-Shipping.exe|keel\keel.dll|keel\keel.ini", "everything is put back");
            KeelZip.Install(zip, game);
            Is(File.ReadAllText(Path.Combine(bin, "keel", "keel.dll")), "new " + at + "keel/keel.dll", "an update");
            Is(File.ReadAllText(Path.Combine(bin, "keel", "keel.ini")), "mine", "keeps the options");
            File.Delete(Path.Combine(bin, "dsound.dll"));
            Yes(Fails(() => KeelZip.Install(Zip(temp, "mod.zip", "M/mod.ini"), game)).Contains("not a Keel download"), "not Keel");
        }
    }
}
