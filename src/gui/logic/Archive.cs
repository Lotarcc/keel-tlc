using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;

namespace Keel.Manager
{
    /// <summary>A file with Keel itself in it, and maybe mods, as far as the player must know it beforehand.</summary>
    public sealed record KeelDownload(string Version, IReadOnlyList<string> Mods)
    {
        /// <summary>Null if it is something else: a mod, a damaged file, a folder.</summary>
        public static KeelDownload? Look(string path)
        {
            if (!path.EndsWith(".zip", StringComparison.OrdinalIgnoreCase)) return null;
            try
            {
                using var zip = ZipFile.OpenRead(path); // the way KeelZip unpacks it
                return KeelZip.Prefix(zip.Entries.Select(e => e.FullName)) is string prefix ? new KeelDownload(VersionIn(zip, prefix), KeelZip.ModsIn(zip.Entries.Select(e => e.FullName), prefix)) : null;
            }
            catch (Exception e) when (e is IOException || e is InvalidDataException || e is UnauthorizedAccessException || e is NotSupportedException || e is ArgumentException)
            {
                return null; // keelctl says what is wrong with it
            }
        }

        /// <summary>A sentence about the version in the game and this one.</summary>
        public string Compared(string installed)
        {
            if (installed.Length == 0) return "Keel is not in the game yet.";
            var (now, then) = (SemVersion.Parse(installed), SemVersion.Parse(Version));
            return $"It replaces the one in the game, {installed}." + (now != null && then != null && then.CompareTo(now) < 0 ? " This one is older." : "");
        }

        static string VersionIn(ZipArchive zip, string prefix)
        {
            var dll = zip.Entries.First(e => KeelZip.Slashes(e.FullName).Equals(prefix + KeelZip.Loader, StringComparison.OrdinalIgnoreCase));
            var file = Path.GetTempFileName(); // Windows reads the version only from a file
            try
            {
                dll.ExtractToFile(file, true);
                return FileVersionInfo.GetVersionInfo(file).ProductVersion?.Trim() ?? "";
            }
            finally
            {
                KeelZip.TryDelete(file);
            }
        }
    }

    /// <summary>Puts Keel itself into the game from its download. Mods go through keelctl; Keel cannot, because it brings keelctl along.</summary>
    public static class KeelZip
    {
        public const string Loader = "keel/keel.dll";
        const string Proxy = "dsound.dll";
        const long Largest = 256L << 20;
        // The player's own things; a download has no business there.
        static readonly string[] Theirs = { "mods", "config", "data", "state", "profiles" };

        /// <summary>The folders in front of dsound.dll and keel/keel.dll, or null if this is not a Keel download.</summary>
        public static string? Prefix(IEnumerable<string> names)
        {
            var all = new HashSet<string>(names.Select(Slashes), StringComparer.OrdinalIgnoreCase);
            return all.Where(n => n.EndsWith(Loader, StringComparison.OrdinalIgnoreCase)).Select(n => n.Substring(0, n.Length - Loader.Length))
                .FirstOrDefault(p => (p.Length == 0 || p.EndsWith("/", StringComparison.Ordinal)) && all.Contains(p + Proxy));
        }
        public static string Slashes(string s) => s.Replace('\\', '/');

        /// <summary>The folders in keel\mods. Install leaves them out: mods go through keelctl.</summary>
        public static IReadOnlyList<string> ModsIn(IEnumerable<string> names, string prefix)
        {
            var mods = prefix + "keel/mods/";
            return names.Select(Slashes).Where(n => n.StartsWith(mods, StringComparison.OrdinalIgnoreCase) && n.IndexOf('/', mods.Length) > mods.Length)
                .Select(n => n.Substring(mods.Length, n.IndexOf('/', mods.Length) - mods.Length)).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        }

        /// <summary>The file inside the exe's folder an entry becomes, or null to leave it out.</summary>
        public static string? Target(string name)
        {
            if (name.Equals(Proxy, StringComparison.OrdinalIgnoreCase)) return Proxy;
            var parts = name.Split('/');
            if (parts.Length < 2 || !parts[0].Equals("keel", StringComparison.OrdinalIgnoreCase) || parts[parts.Length - 1].Length == 0) return null;
            if (parts.Any(p => p.Length == 0 || p.Trim(' ', '.').Length == 0 || p.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)) return null;
            if (Theirs.Contains(parts[1], StringComparer.OrdinalIgnoreCase)) return null;
            return string.Join("\\", parts);
        }

        /// <summary>dsound.dll in the game is ours, or not there.</summary>
        public static bool ProxyIsFree(string bin)
        {
            var f = Path.Combine(bin, Proxy);
            return !File.Exists(f) || FileVersionInfo.GetVersionInfo(f).ProductName == "Keel";
        }

        /// <summary>Installs or updates Keel. Either all files change or none.</summary>
        public static void Install(string file, string game)
        {
            var bin = GamePlace.Bin(game) ?? throw new KeelException("The game was not found in " + game + ".");
            if (GamePlace.Running(bin)) throw new KeelException("The game is running. Close it, then try again.");
            if (!ProxyIsFree(bin)) throw new KeelException("There is already a dsound.dll from another program next to the game's exe. Keel needs that name, so nothing was changed. Remove the other program first.");
            var done = new List<(string To, bool Had)>();
            var fresh = new List<string>();
            try
            {
                using (var zip = ZipFile.OpenRead(file))
                {
                    var prefix = Prefix(zip.Entries.Select(e => e.FullName)) ?? throw new KeelException("This is not a Keel download: dsound.dll and keel\\keel.dll are missing in it.");
                    if (zip.Entries.Sum(e => e.Length) > Largest) throw new KeelException("This file unpacks to more than 256 MB. That is not a Keel download.");
                    foreach (var e in zip.Entries)
                    {
                        var name = Slashes(e.FullName);
                        if (!name.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) || Target(name.Substring(prefix.Length)) is not string t) continue;
                        var to = Path.Combine(bin, t);
                        if (t.Equals("keel\\keel.ini", StringComparison.OrdinalIgnoreCase) && File.Exists(to)) continue; // the player's options
                        Directory.CreateDirectory(Path.GetDirectoryName(to));
                        fresh.Add(to);
                        using var from = e.Open();
                        using var f = File.Create(to + ".new");
                        from.CopyTo(f);
                    }
                }
                foreach (var to in fresh)
                {
                    // A running program, this one for example, can be renamed but not overwritten.
                    bool had = File.Exists(to);
                    if (had)
                    {
                        File.Delete(to + ".old");
                        File.Move(to, to + ".old");
                    }
                    done.Add((to, had));
                    File.Move(to + ".new", to);
                }
                Directory.CreateDirectory(Path.Combine(bin, "keel", "mods"));
            }
            catch (Exception e)
            {
                foreach (var (to, had) in done)
                {
                    File.Delete(to);
                    if (had) File.Move(to + ".old", to);
                }
                foreach (var to in fresh) File.Delete(to + ".new");
                if (e is InvalidDataException) throw new KeelException("The file is damaged or not a zip archive. Download it again.", e);
                if (e is UnauthorizedAccessException) throw new KeelException("Windows did not allow writing to the game folder. Close the game and other mod tools, then try again.", e);
                if (e is IOException) throw new KeelException("The files could not be written, and nothing was changed: " + e.Message, e);
                throw;
            }
            foreach (var to in fresh) TryDelete(to + ".old");
        }

        /// <summary>For what is still in use now; the next start of this program tries again.</summary>
        public static void TryDelete(string f)
        {
            try
            {
                File.Delete(f);
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException)
            {
            }
        }
    }
}
