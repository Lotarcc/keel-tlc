using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace Keel.Manager
{
    /// <summary>What the manager itself remembers, in manager.ini in its own folder. Everything about mods is keelctl's.</summary>
    public sealed class Options
    {
        readonly string file;
        /// <summary>The Voyage folder, if the player had to choose it.</summary>
        public string Game { get; set; } = "";
        /// <summary>The player allowed asking GitHub for updates. Off until then.</summary>
        public bool Online { get; set; }

        public Options(string folder)
        {
            Folder = folder;
            file = Path.Combine(folder, "manager.ini");
            try
            {
                if (File.Exists(file)) Read(File.ReadAllLines(file));
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException)
            {
                // starts with the defaults
            }
        }
        public string Folder { get; }
        public static string DefaultFolder => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "KeelManager");

        void Read(IEnumerable<string> lines)
        {
            foreach (var l in lines.Select(l => l.Trim()).Where(l => l.Length > 0 && l[0] != '#' && l[0] != ';'))
            {
                int q = l.IndexOf('=');
                if (q < 0) continue;
                string k = l.Substring(0, q).Trim(), v = l.Substring(q + 1).Trim();
                if (k == "game") Game = v;
                if (k == "online") Online = v == "true";
            }
        }

        public void Save()
        {
            try
            {
                Directory.CreateDirectory(Folder);
                File.WriteAllText(file, $"[manager]\r\ngame = {Game}\r\nonline = {(Online ? "true" : "false")}\r\n");
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException)
            {
                throw new KeelException("The choice could not be saved: " + e.Message, e);
            }
        }
    }
}
