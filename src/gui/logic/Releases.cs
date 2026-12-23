using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;

namespace Keel.Manager
{
    /// <summary>Where a mod says its new versions are: "github:owner/repo" or "nexus:123" in mod.ini.</summary>
    public sealed record UpdateSource(string Site, string Id)
    {
        // The names go into a web address, so only what the two sites allow in them gets through.
        static readonly Regex Repo = new Regex(@"^[A-Za-z0-9](?:[A-Za-z0-9-]{0,38})/[A-Za-z0-9._-]{1,100}$", RegexOptions.CultureInvariant);
        static readonly Regex Number = new Regex(@"^[0-9]{1,10}$", RegexOptions.CultureInvariant);

        public static UpdateSource? Parse(string s)
        {
            int c = s.IndexOf(':');
            if (c < 0) return null;
            string site = s.Substring(0, c).Trim().ToLowerInvariant(), id = s.Substring(c + 1).Trim();
            if (site == "github" && Repo.IsMatch(id) && !id.EndsWith("/.", StringComparison.Ordinal) && !id.EndsWith("/..", StringComparison.Ordinal))
                return new UpdateSource(site, id);
            return site == "nexus" && Number.IsMatch(id) ? new UpdateSource(site, id) : null;
        }

        public bool CanCheck => Site == "github";
        public string Page => Site == "github" ? "https://github.com/" + Id + "/releases" : "https://www.nexusmods.com/thelastcaretaker/mods/" + Id;
        public string SiteName => Site == "github" ? "GitHub" : "Nexus Mods";
    }

    public sealed record Asset(string Name, string Url, long Size, string Sha256);

    /// <summary>Archive is null when a release has no .zip, or several and none is clearly the right one.</summary>
    public sealed record Release(string Version, string Notes, string Published, string Page, Asset? Archive, Asset? Sums)
    {
        static readonly Regex Tag = new Regex(@"^(?<name>.*?)[-_/ ]?v?(?<version>\d+(?:\.\d+){0,2}(?:-[0-9A-Za-z.-]+)?(?:\+\S*)?)$",
            RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
        static readonly string[] NotTheMod = { "src", "source", "sources", "symbols", "pdb", "debug", "sdk", "manager" };

        /// <summary>
        /// The newest release worth showing, or null if there is none above the installed version. Previews are offered only to who
        /// has one already, or if the project never made anything else.
        /// </summary>
        public static Release? Newest(Json releases, string id, string installed)
        {
            var have = SemVersion.Parse(installed);
            var all = releases.Items.Where(r => !r["draft"].Flag).Select(r => (json: r, version: VersionOf(r["tag_name"].Text, id)))
                .Where(r => r.version != null).ToList();
            bool Preview((Json json, SemVersion? version) r) => r.json["prerelease"].Flag || r.version!.Pre.Length > 0;
            if (string.IsNullOrEmpty(have?.Pre) && all.Any(r => !Preview(r))) all.RemoveAll(Preview);
            var best = all.OrderByDescending(r => r.version).FirstOrDefault();
            if (best.version == null || have != null && best.version.CompareTo(have) <= 0) return null;

            var j = best.json;
            var assets = j["assets"].Items.Select(ReadAsset).Where(a => a.Url.StartsWith("https://", StringComparison.Ordinal)).ToList();
            return new Release(best.version.ToString(), Plain(j["body"].Text), j["published_at"].Text, j["html_url"].Text, Pick(assets, id),
                assets.FirstOrDefault(a => a.Name.Equals("SHA256SUMS", StringComparison.OrdinalIgnoreCase) || a.Name.Equals("SHA256SUMS.txt", StringComparison.OrdinalIgnoreCase)));
        }

        /// <summary>v1.2.3 or MyMod-1.2.3. A repository with several mods names the mod in the tag; those of others are left out.</summary>
        static SemVersion? VersionOf(string tag, string id)
        {
            var m = Tag.Match(tag.Trim());
            if (!m.Success) return null;
            var name = m.Groups["name"].Value;
            bool ours = name.Length == 0 || Same(name, "release") || Same(name, "version") || Same(name, id);
            return ours ? SemVersion.Parse(m.Groups["version"].Value) : null;
        }

        static Asset ReadAsset(Json a)
        {
            var d = a["digest"].Text;
            return new Asset(a["name"].Text, a["browser_download_url"].Text, (long)a["size"].Number,
                d.StartsWith("sha256:", StringComparison.OrdinalIgnoreCase) ? d.Substring(7) : "");
        }

        static Asset? Pick(IEnumerable<Asset> assets, string id)
        {
            var zips = assets.Where(a => a.Name.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
                .Where(a => !Words(a.Name).Intersect(NotTheMod.Except(Words(id))).Any()).ToList();
            if (zips.Count == 1) return zips[0];
            // Keel-1.0.0.zip next to KeelManager-1.0.0.zip: the one that is named exactly like the mod
            var exact = zips.Where(a => Regex.IsMatch(a.Name, "^" + Regex.Escape(id) + @"([-_ ]?v?\d[^a-zA-Z]*)?\.zip$", RegexOptions.IgnoreCase)).ToList();
            if (exact.Count == 1) return exact[0];
            var named = zips.Where(a => Letters(a.Name).StartsWith(Letters(id), StringComparison.Ordinal)).ToList();
            return named.Count == 1 ? named[0] : null;
        }
        static IEnumerable<string> Words(string s) => Regex.Split(s.ToLowerInvariant(), "[^a-z0-9]+");
        static string Letters(string s) => Regex.Replace(s.ToLowerInvariant(), "[^a-z0-9]", "");
        static bool Same(string a, string b) => Letters(a) == Letters(b);

        /// <summary>Release notes are Markdown; this leaves the words.</summary>
        public static string Plain(string s)
        {
            s = s.Replace("\r\n", "\n");
            s = Regex.Replace(s, @"<!--.*?-->|<[a-zA-Z/][^>\n]*>", "", RegexOptions.Singleline);
            s = Regex.Replace(s, @"!\[[^\]]*\]\([^)]*\)", "");
            s = Regex.Replace(s, @"\[([^\]]+)\]\([^)]*\)", "$1");
            s = Regex.Replace(s, @"^[ \t]*#{1,6}[ \t]*", "", RegexOptions.Multiline);
            s = Regex.Replace(s, @"^([ \t]*)[-*+][ \t]+", "$1\u2022 ", RegexOptions.Multiline);
            s = Regex.Replace(s, @"\*\*(.+?)\*\*|`([^`\n]+)`", "$1$2");
            s = Regex.Replace(s, @"(?<![\w*])[*_](?=\S)([^*_\n]+)(?<=\S)[*_](?![\w*])", "$1");
            return Regex.Replace(s, @"\n{3,}", "\n\n").Trim();
        }

        /// <summary>The checksum of a file in the text sha256sum writes: "hash  name" or "hash *name" in each line.</summary>
        public static string? SumOf(string sums, string file) => sums.Split('\n')
            .Select(l => Regex.Match(l.Trim(), @"^([0-9a-fA-F]{64})[ \t]+\*?(?:\./)?(.+)$")).Where(m => m.Success && m.Groups[2].Value == file)
            .Select(m => m.Groups[1].Value.ToLowerInvariant()).FirstOrDefault();
    }
}
