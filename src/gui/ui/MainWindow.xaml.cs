using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Automation.Peers;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace Keel.Manager
{
    public enum Tone { Info, Good, Bad, Busy }

    /// <summary>One page. Show is called when it appears and when something it shows may have changed.</summary>
    public abstract class Screen : UserControl
    {
        protected Screen(MainWindow main)
        {
            Main = main;
            Focusable = false;
        }
        protected MainWindow Main { get; }
        protected Keelctl Ctl => Main.Ctl;
        public abstract Task Show();
        /// <summary>Something the player changed here is not stored yet; Save stores it, and returns false if that failed.</summary>
        public virtual bool Unsaved => false;
        public virtual Task<bool> Save() => Task.FromResult(true);
        /// <summary>The page in the list at the left this belongs to.</summary>
        public virtual string Tab => GetType().Name.Replace("Screen", "");
    }

    /// <summary>The frame around the pages: where the game is, what is installed, messages, installing, playing.</summary>
    public partial class MainWindow : Window
    {
        readonly DispatcherTimer watch = new DispatcherTimer { Interval = TimeSpan.FromSeconds(4) };
        DateTime seen;
        int working;
        bool restoring, closing;

        public Keelctl Ctl { get; }
        public Options Options { get; }
        public Web Web { get; }
        public Place Place { get; private set; } = Place.None;
        public Listing Listing { get; private set; } = Listing.Empty;

        public MainWindow(Keelctl ctl, Options options, Web web)
        {
            (Ctl, Options, Web) = (ctl, options, web);
            InitializeComponent();
            SourceInitialized += (s, e) => Theme.TitleBar(this);
            Loaded += async (s, e) => await Start();
            // The game may start, stop or write a problem while this window is open.
            Activated += async (s, e) => await Look();
            watch.Tick += async (s, e) =>
            {
                if (IsActive) await Look();
            };
            DragEnter += Dragging;
            DragOver += Dragging;
            DragLeave += (s, e) => DropHint.Visibility = Visibility.Collapsed;
            Drop += Dropped;
            Closing += SaveFirst;
            KeyDown += (s, e) =>
            {
                if (e.Key != Key.F5) return;
                e.Handled = true;
                _ = Work("Looking again", Refresh);
            };
        }

        /// <summary>Finds the game and shows the mods, or the first page when something is missing.</summary>
        public Task Start() => Work("Looking for the game", async () =>
        {
            watch.Stop();
            Place = Place.None;
            Listing = Listing.Empty;
            if (Ctl.Game.Length > 0 && GamePlace.Bin(Ctl.Game) == null) Ctl.Game = ""; // moved since it was chosen
            try
            {
                if (Ctl.Exe != null) Place = await Ctl.Where();
            }
            catch (KeelException)
            {
                // not found; the first page says what to do
            }
            bool ready = Place.Found && Place.Installed;
            Pages.IsEnabled = ready;
            PlayButton.IsEnabled = ready && !restoring;
            if (ready)
            {
                await Load();
                await Open(new ModsScreen(this));
                watch.Start();
            }
            else
            {
                ShowState();
                await Open(new WelcomeScreen(this));
            }
        });

        async Task Load()
        {
            Listing = await Ctl.List();
            seen = DateTime.UtcNow;
            ShowState();
        }

        /// <summary>Reads everything again and lets the page show it.</summary>
        public async Task Refresh()
        {
            if (!Place.Installed)
            {
                await Start();
                return;
            }
            await Load();
            if (Stage.Content is Screen s) await s.Show();
        }

        /// <summary>The quiet version for the timer: no message, and the page changes only if something did.</summary>
        async Task Look()
        {
            if (!Place.Installed || working > 0 || DateTime.UtcNow - seen < TimeSpan.FromSeconds(3)) return;
            seen = DateTime.UtcNow;
            try
            {
                var now = await Ctl.List();
                if (working > 0) return;
                bool same = Same(now, Listing);
                Listing = now;
                ShowState();
                if (!same && Stage.Content is Screen s) await s.Show();
            }
            catch (KeelException)
            {
                // said when the player does something
            }
        }
        static bool Same(Listing a, Listing b) => a with { Mods = b.Mods } == b && a.Mods.Count == b.Mods.Count
            && a.Mods.Zip(b.Mods, (x, y) => x with { Requires = y.Requires, NeededBy = y.NeededBy } == y && x.Requires.SequenceEqual(y.Requires) && x.NeededBy.SequenceEqual(y.NeededBy)).All(x => x);

        void ShowState()
        {
            KeelVersion.Text = Listing.Keel;
            GameState.Text = !Place.Installed ? "" : Listing.Running ? "The game is running." + (Listing.Build.Length > 0 ? "\nBuild " + Listing.Build : "") : "The game is not running.";
            PlayButton.Content = Listing.Running ? "Running" : "Play";
            PlayButton.IsEnabled = Place.Installed && !Listing.Running && !restoring;
        }

        /// <summary>The game must not start while its saves are being replaced.</summary>
        public bool Restoring
        {
            set
            {
                restoring = value;
                ShowState();
            }
        }

        async void SaveFirst(object sender, System.ComponentModel.CancelEventArgs e)
        {
            if (!closing && !(Stage.Content is Screen s && s.Unsaved)) return;
            e.Cancel = true;
            if (closing) return; // clicked again while it saves
            closing = true;
            try
            {
                if (!await ((Screen)Stage.Content).Save()) return; // the message says why
                await Dispatcher.Yield(); // a window cannot be closed from within its own Closing
            }
            finally
            {
                closing = false;
            }
            Close();
        }

        public async Task Open(Screen s)
        {
            Stage.Content = s;
            foreach (RadioButton b in Pages.Children)
                if ((string)b.Content == s.Tab && b.IsChecked != true)
                {
                    b.Checked -= Navigate; // only shown, not clicked
                    b.IsChecked = true;
                    b.Checked += Navigate;
                }
            await s.Show();
        }

        async void Navigate(object sender, RoutedEventArgs e)
        {
            Screen s = sender == NavMods ? new ModsScreen(this) : sender == NavProfiles ? new ProfilesScreen(this) : sender == NavSaves ? new SavesScreen(this)
                : sender == NavUpdates ? new UpdatesScreen(this) : (Screen)new HelpScreen(this);
            CloseNotice();
            await Work("Loading", () => Open(s));
        }

        /// <summary>
        /// Runs something that may take a while or fail. Says what is going on if it takes longer than a moment, and says it in the
        /// message at the bottom if it fails. The button that started it rests meanwhile.
        /// </summary>
        public async Task<bool> Work(string what, Func<Task> job, UIElement? button = null)
        {
            ++working;
            bool focused = button?.IsKeyboardFocused == true;
            if (button != null) button.IsEnabled = false;
            using var stop = new System.Threading.CancellationTokenSource();
            _ = Task.Delay(500, stop.Token).ContinueWith(t => Say(what + "\u2026", Tone.Busy), stop.Token, TaskContinuationOptions.OnlyOnRanToCompletion, TaskScheduler.FromCurrentSynchronizationContext());
            try
            {
                await job();
                return true;
            }
            catch (OperationCanceledException)
            {
                return false;
            }
            catch (Exception e)
            {
                Say(e is KeelException ? e.Message : "That did not work: " + e.Message, Tone.Bad);
                return false;
            }
            finally
            {
                stop.Cancel();
                --working;
                if (working == 0 && tone == Tone.Busy) CloseNotice();
                if (button != null)
                {
                    button.IsEnabled = true;
                    if (focused) button.Focus();
                }
            }
        }

        // ---- messages

        Tone tone;
        Action? act;

        public void Say(string text, Tone how = Tone.Info, string? action = null, Action? then = null)
        {
            tone = how;
            act = then;
            NoticeText.Text = text;
            NoticeIcon.Text = how switch { Tone.Good => "\uE73E", Tone.Bad => "\uE783", Tone.Busy => "\uE916", _ => "\uE946" };
            AutomationProperties.SetName(NoticeIcon, how switch { Tone.Good => "Done", Tone.Bad => "Problem", Tone.Busy => "Working", _ => "Note" });
            NoticeIcon.SetResourceReference(TextBlock.ForegroundProperty, how switch { Tone.Good => "Good", Tone.Bad => "Bad", _ => "Muted" });
            NoticeAction.Content = action;
            NoticeAction.Visibility = action == null ? Visibility.Collapsed : Visibility.Visible;
            NoticeAction.Click -= Act;
            NoticeAction.Click += Act;
            NoticeClose.Visibility = how == Tone.Busy ? Visibility.Collapsed : Visibility.Visible;
            NoticeProgress.Visibility = Visibility.Collapsed;
            Notice.Visibility = Visibility.Visible;
            if (AutomationPeer.ListenerExists(AutomationEvents.LiveRegionChanged))
                UIElementAutomationPeer.CreatePeerForElement(NoticeText)?.RaiseAutomationEvent(AutomationEvents.LiveRegionChanged);
        }
        void Act(object sender, RoutedEventArgs e) => act?.Invoke();

        /// <summary>How far a download is, 0 to 1, below the message.</summary>
        public void Progress(double done)
        {
            NoticeProgress.Value = done;
            NoticeProgress.Visibility = Visibility.Visible;
        }

        public void CloseNotice() => Notice.Visibility = Visibility.Collapsed;
        void CloseNotice(object sender, RoutedEventArgs e) => CloseNotice();

        public bool Ask(string title, string text, string yes, bool careful = false) => new AskWindow(title, text, yes, careful) { Owner = this }.ShowDialog() == true;

        // ---- opening things outside

        /// <summary>A web address, from us or from a mod. Only http and https get through.</summary>
        public void Browse(string url)
        {
            if (Links.Safe(url) is string safe) Shell(safe);
            else Say("The mod gives no usable web address.", Tone.Bad);
        }
        public void OpenFolder(string folder)
        {
            if (Directory.Exists(folder)) Shell(folder);
            else Say("The folder is not there yet: " + folder, Tone.Info);
        }
        public void OpenFile(string file)
        {
            if (File.Exists(file)) Shell(file);
            else Say("The file is not there yet. It is written when the game starts with Keel.", Tone.Info);
        }
        public void ShowFile(string file) => Shell("explorer.exe", "/select,\"" + file + "\"");
        void Shell(string what, string args = "")
        {
            try
            {
                Process.Start(new ProcessStartInfo(what, args) { UseShellExecute = true })?.Dispose();
            }
            catch (Exception e) when (e is System.ComponentModel.Win32Exception || e is FileNotFoundException)
            {
                Say("Windows could not open it: " + e.Message, Tone.Bad);
            }
        }

        void Play(object sender, RoutedEventArgs e)
        {
            if (Place.Store == "epic")
            {
                Say("This copy belongs to the Epic launcher. Start the game there; Keel starts with it.", Tone.Info);
                return;
            }
            Say("Steam is starting the game.", Tone.Info);
            Shell(GamePlace.Play);
        }

        // ---- installing

        void Dragging(object sender, DragEventArgs e)
        {
            bool files = e.Data.GetDataPresent(DataFormats.FileDrop) && OwnedWindows.Count == 0;
            e.Effects = files ? DragDropEffects.Copy : DragDropEffects.None;
            e.Handled = true;
            DropHint.Visibility = files ? Visibility.Visible : Visibility.Collapsed;
        }
        async void Dropped(object sender, DragEventArgs e)
        {
            DropHint.Visibility = Visibility.Collapsed;
            e.Handled = true;
            if (OwnedWindows.Count == 0 && e.Data.GetData(DataFormats.FileDrop) is string[] files)
            {
                Activate(); // so that a question does not open behind the window it was dragged from
                await Install(files);
            }
        }

        public async Task Install(params string[] files)
        {
            foreach (var f in files) await InstallOne(f);
        }

        async Task InstallOne(string file)
        {
            var name = Path.GetFileName(file);
            IReadOnlyList<Installed>? done = null;
            await Work("Installing " + name, async () =>
            {
                if (await Task.Run(() => KeelDownload.Look(file)) is KeelDownload keel)
                {
                    await InstallKeel(file, keel);
                    return;
                }
                if (!Place.Installed) throw new KeelException($"{name} is not a Keel download. Install Keel first, then add mods.");
                done = await InstallMods(file);
                await Refresh();
                if (done != null && Stage.Content is ModsScreen s) s.Select(done[0].Id);
            });
            if (done != null) Say(string.Join("\n", done), done.Any(d => d.Warnings.Count > 0) ? Tone.Info : Tone.Good);
        }

        /// <summary>
        /// Asks if there are several mods in it, and before a program goes in; trusted is a mod whose program the player has already.
        /// Null if the player does not want them.
        /// </summary>
        public async Task<IReadOnlyList<Installed>?> InstallMods(string file, string? trusted = null)
        {
            bool all = false, programs = false;
            while (true)
                try
                {
                    return await Ctl.Install(file, all, programs);
                }
                catch (KeelException e) when (!all && e.Mods.Count > 1)
                {
                    if (!Ask("Install all of them?", $"There are {e.Mods.Count} mods in {Path.GetFileName(file)}: {string.Join(", ", e.Mods)}.", "Install all")) return null;
                    all = true;
                }
                catch (KeelException e) when (!programs && e.Programs.Count > 0)
                {
                    if (!e.Programs.All(p => p.Id.Equals(trusted, StringComparison.OrdinalIgnoreCase)) && !AskAbout(e.Programs)) return null;
                    programs = true;
                }
        }
        bool AskAbout(IReadOnlyList<ModWithProgram> mods)
        {
            bool one = mods.Count == 1;
            var had = one ? Listing.Mods.FirstOrDefault(m => m.Id.Equals(mods[0].Id, StringComparison.OrdinalIgnoreCase)) : null;
            return Ask(one ? "This mod contains a program" : "These mods contain programs",
                $"There is a DLL in {string.Join(", ", mods)}. That is an ordinary program: it runs with the game and can do everything you can do on this PC, also read, change or delete your files. Keel cannot limit it, and nobody has checked it for you."
                    + (had != null && !had.Code ? " The version you have now does without one." : "")
                    + $"\n\nInstall {(one ? "it" : "them")} only if you trust the person who made {(one ? "it" : "them")} and the place you got {(one ? "it" : "them")} from.",
                one ? "Install it" : "Install them", true);
        }

        /// <summary>From a file of the player's own. Asks first, because Keel is a program too, and installs the mods that come with it.</summary>
        async Task InstallKeel(string file, KeelDownload keel)
        {
            var name = Path.GetFileName(file);
            var mods = string.Join(", ", keel.Mods);
            if (Place.Found && !Ask(Listing.Keel.Length > 0 ? "Replace Keel itself?" : "Install Keel from this file?",
                    $"{name} contains Keel {keel.Version}".TrimEnd() + $" itself. {keel.Compared(Listing.Keel)}\n\nKeel is an ordinary program: it runs with the game and can do everything you can do on this PC. Go on only if you got this file from Keel's own page or from somebody you trust."
                        + (mods.Length > 0 ? "\n\nMods in the same file are installed after it: " + mods + "." : ""),
                    Listing.Keel.Length > 0 ? "Replace it" : "Install it", true)) return;
            await InstallKeel(file);
            if (mods.Length == 0) return;
            var now = Listing.Keel.Length > 0 ? $"Keel {Listing.Keel} is installed." : "Keel is installed.";
            IReadOnlyList<Installed>? done;
            try
            {
                done = await InstallMods(file);
            }
            catch (KeelException e)
            {
                throw new KeelException($"{now} The mods in the file are not: {e.Message}", e);
            }
            await Refresh();
            Say(done == null ? $"{now} The mods in the file were not installed: {mods}." : now + "\n" + string.Join("\n", done), Tone.Info);
        }

        /// <summary>From a Keel zip, for the first time or as an update.</summary>
        public async Task InstallKeel(string file)
        {
            if (!Place.Found) throw new KeelException("Choose the game's folder first, then the Keel download.");
            await Task.Run(() => KeelZip.Install(file, Place.Game));
            await Start();
            Say(Listing.Keel.Length > 0 ? $"Keel {Listing.Keel} is installed." : "Keel is installed.", Tone.Good);
        }

        public async Task UseGame(string folder)
        {
            var game = await Task.Run(() => GamePlace.From(folder))
                       ?? throw new KeelException("The game is not in this folder. Choose the folder called Voyage; Steam shows it with Manage, Browse local files.");
            Options.Game = Ctl.Game = game;
            Options.Save();
            await Start();
        }
    }
}
