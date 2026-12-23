using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;

namespace Keel.Manager
{
    /// <summary>The folders of the game.</summary>
    public static class GamePlace
    {
        public const string Play = "steam://rungameid/1783560";

        /// <summary>The folder with the game's exe inside the Voyage folder, or null.</summary>
        public static string? Bin(string game)
        {
            if (game.Length == 0) return null;
            try
            {
                var b = Path.Combine(game, "Voyage", "Binaries", "Win64");
                return Directory.Exists(b) && Directory.EnumerateFiles(b, "*-Win64-Shipping.exe").Any() ? b : null;
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException || e is ArgumentException)
            {
                return null;
            }
        }

        /// <summary>The Voyage folder that is meant by a chosen folder: itself, one above it, or the library it is in.</summary>
        public static string? From(string chosen)
        {
            IEnumerable<string> Near()
            {
                yield return chosen;
                yield return Path.Combine(chosen, "Voyage");
                yield return Path.Combine(chosen, "common", "Voyage");
                yield return Path.Combine(chosen, "steamapps", "common", "Voyage");
                for (var up = Directory.GetParent(chosen); up != null; up = up.Parent) yield return up.FullName;
            }
            return chosen.Length == 0 ? null : Near().FirstOrDefault(d => Bin(d) != null);
        }

        /// <summary>A program with the name of the game's exe is running.</summary>
        public static bool Running(string bin) => Directory.EnumerateFiles(bin, "*-Win64-Shipping.exe").Any(f =>
        {
            var all = Process.GetProcessesByName(Path.GetFileNameWithoutExtension(f));
            foreach (var p in all) p.Dispose();
            return all.Length > 0;
        });
    }
}
