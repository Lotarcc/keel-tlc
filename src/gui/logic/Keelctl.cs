using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace Keel.Manager
{
    /// <summary>A failure with a sentence for the player.</summary>
    public sealed class KeelException : Exception
    {
        public KeelException(string text, Exception? inner = null) : base(text, inner)
        {
        }
        /// <summary>The mods in question, if it is about several.</summary>
        public IReadOnlyList<string> Mods { get; set; } = new string[0];
        /// <summary>Not installed yet: these mods have programs in them, and the player must agree first.</summary>
        public IReadOnlyList<ModWithProgram> Programs { get; set; } = new ModWithProgram[0];
    }

    /// <summary>
    /// Runs keelctl.exe and reads its answer. All work on mods, settings, profiles and saves happens there, so that the window,
    /// the command line and the game never disagree.
    /// </summary>
    public sealed class Keelctl
    {
        static readonly TimeSpan Patience = TimeSpan.FromMinutes(10); // a large archive on a slow disk
        readonly SemaphoreSlim one = new SemaphoreSlim(1); // in the order of the clicks, never two at once
        readonly string? next; // to the manager

        public Keelctl(string? folder) => next = folder == null ? null : Path.Combine(folder, "keelctl.exe");

        /// <summary>The Voyage folder the player chose; empty lets keelctl look for it.</summary>
        public string Game { get; set; } = "";

        /// <summary>Next to this program, else in the game.</summary>
        public string? Exe => new[] { next, GamePlace.Bin(Game) is string b ? Path.Combine(b, "keel", "keelctl.exe") : null }
            .FirstOrDefault(p => p != null && File.Exists(p));

        public async Task<Json> Run(params string[] args)
        {
            await one.WaitAsync().ConfigureAwait(false);
            try
            {
                var exe = Exe ?? throw new KeelException("keelctl.exe is missing. It belongs into the same folder as KeelManager.exe: unpack the whole download again.");
                var line = Line(Game, args);
                var (text, error) = await Task.Run(() => Start(exe, line)).ConfigureAwait(false); // starting a program can take a moment
                return Read(text, error);
            }
            finally
            {
                one.Release();
            }
        }

        /// <summary>The options come first: behind a "--" keelctl takes everything as plain words.</summary>
        public static string Line(string game, params string[] args) =>
            string.Join(" ", new[] { "--json" }.Concat(game.Length > 0 ? new[] { "--game", game } : new string[0]).Concat(args).Select(Quote));

        /// <summary>The answer, or its error as an exception.</summary>
        public static Json Read(string text, string error = "")
        {
            Json j = default;
            try
            {
                j = Json.Parse(text);
            }
            catch (FormatException)
            {
                // handled with an answer of another kind below
            }
            if (!j["ok"].Exists)
            {
                var said = error.Trim();
                throw new KeelException(said.Length > 0 ? said : "keelctl gave no usable answer. It may be older than this manager: download both again.");
            }
            if (j["ok"].Flag) return j;
            var why = j["error"].Text;
            throw new KeelException(why.Length > 0 ? why : "keelctl could not do that and did not say why.") 
            {
                Mods = j["mods"].Texts,
                Programs = j["needs_consent"].Flag ? j["programs"].Items.Select(ModWithProgram.Read).ToList() : new List<ModWithProgram>()
            };
        }

        static async Task<(string, string)> Start(string exe, string args)
        {
            using var p = new Process
            {
                StartInfo = new ProcessStartInfo(exe, args)
                {
                    UseShellExecute = false,
                    CreateNoWindow = true,
                    RedirectStandardInput = true,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    StandardOutputEncoding = Encoding.UTF8,
                    StandardErrorEncoding = Encoding.UTF8,
                    WorkingDirectory = Path.GetDirectoryName(exe)
                },
                EnableRaisingEvents = true
            };
            var gone = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
            p.Exited += (s, e) => gone.TrySetResult(true);
            try
            {
                p.Start();
            }
            catch (System.ComponentModel.Win32Exception e)
            {
                throw new KeelException("keelctl.exe could not be started: " + e.Message, e);
            }
            p.StandardInput.Close(); // a question nobody can answer ends at once
            var text = p.StandardOutput.ReadToEndAsync();
            var error = p.StandardError.ReadToEndAsync();
            if (await Task.WhenAny(gone.Task, Task.Delay(Patience)).ConfigureAwait(false) != gone.Task)
            {
                try
                {
                    p.Kill();
                }
                catch (InvalidOperationException)
                {
                    // it ended just now
                }
                throw new KeelException("keelctl did not finish within ten minutes and was stopped.");
            }
            return (await text.ConfigureAwait(false), await error.ConfigureAwait(false));
        }

        /// <summary>As CommandLineToArgvW takes it apart again.</summary>
        public static string Quote(string a)
        {
            if (a.Length > 0 && a.IndexOfAny(new[] { ' ', '\t', '"' }) < 0) return a;
            var r = new StringBuilder("\"");
            int slashes = 0;
            foreach (char c in a)
            {
                if (c == '\\')
                {
                    ++slashes;
                    continue;
                }
                r.Append('\\', c == '"' ? slashes * 2 + 1 : slashes).Append(c);
                slashes = 0;
            }
            return r.Append('\\', slashes * 2).Append('"').ToString();
        }

        public async Task<Place> Where() => Place.Read(await Run("where"));
        public async Task<Listing> List() => Listing.Read(await Run("list"));
        /// <summary>
        /// Several mods in one archive are an exception that names them, until all is set. So are mods with a DLL, until programs is set:
        /// keelctl looks at what it unpacked, so nothing in the archive's list can hide one.
        /// </summary>
        public async Task<IReadOnlyList<Installed>> Install(string archive, bool all = false, bool programs = false) =>
            Installed.Read(await Run(new[] { "install", archive }.Concat(all ? new[] { "--yes" } : new string[0]).Concat(programs ? new[] { "--allow-dll" } : new string[0]).ToArray()));
        public Task Remove(string id) => Run("remove", id, "--yes");
        /// <summary>Returns what keelctl says about it.</summary>
        public async Task<string> Switch(string id, bool on) => (await Run(on ? "enable" : "disable", id))["text"].Text;
        public async Task<IReadOnlyList<Setting>> Settings(string id) =>
            (await Run("settings", id))["settings"].Items.Select(Setting.Read).Where(s => s.Key.Length > 0).ToList();
        public Task Set(string id, string key, string value) => Run(SetWords(id, key, value));
        /// <summary>Behind "--", because a value may look like an option.</summary>
        public static string[] SetWords(string id, string key, string value) => new[] { "settings", id, "--", key, value };
        public Task Reset(string id, string key) => Run("settings", id, key, "--default");
        public async Task<IReadOnlyList<Backup>> Backups() =>
            (await Run("saves"))["backups"].Items.Select(Backup.Read).OrderByDescending(b => b.Time, StringComparer.Ordinal).ToList();
        public Task BackUp() => Run("saves", "backup");
        public Task Restore(string name) => Run("saves", "restore", name, "--yes");
        public async Task<(string Active, IReadOnlyList<Profile> All)> Profiles()
        {
            var j = await Run("profile");
            return (j["active"].Text, j["profiles"].Items.Select(Profile.Read).ToList());
        }
        /// <summary>save, use, delete, export or import. Returns the name keelctl gave an imported one, and what else it has to say.</summary>
        public async Task<(string Name, IReadOnlyList<string> Notes)> ProfileDo(string verb, string argument)
        {
            var j = await Run("profile", verb, argument, "--yes");
            return (j["name"].Text, j["warnings"].Texts);
        }
        public async Task<IReadOnlyList<Check>> Doctor() => (await Run("doctor"))["checks"].Items.Select(Check.Read).ToList();
        /// <summary>Returns the file, and what is missing in it.</summary>
        public async Task<(string File, IReadOnlyList<string> Notes)> Report(string file)
        {
            var j = await Run("report", file, "--yes");
            return (j["file"].Text, j["warnings"].Texts);
        }
    }
}
