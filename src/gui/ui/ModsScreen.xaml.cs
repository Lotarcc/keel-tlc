using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using Microsoft.Win32;

namespace Keel.Manager
{
    public sealed record Fact(string Name, string Text);

    /// <summary>A mod as its row and the details show it.</summary>
    public sealed class ModRow : INotifyPropertyChanged
    {
        bool running;
        readonly Action<ModRow> wants;
        /// <summary>wants: called when the player moves the switch. It stays where it is until the mod really is on or off.</summary>
        public ModRow(Mod m, bool running, Action<ModRow> wants) => (Mod, this.running, this.wants) = (m, running, wants);
        public Mod Mod { get; private set; }
        public void Update(Mod m, bool isRunning)
        {
            (Mod, running) = (m, isRunning);
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(""));
        }
        public event PropertyChangedEventHandler? PropertyChanged;

        public bool On
        {
            get => Mod.Enabled;
            set
            {
                if (value != Mod.Enabled) wants(this);
            }
        }
        public string State => Words.State(Mod, running);
        public string Line => string.Join(" ", new[] { Mod.Version, Mod.Author.Length > 0 ? "by " + Mod.Author : "" }.Where(s => s.Length > 0));
        public bool HasProblem => Mod.Problem.Length > 0;
        public bool HasSettings => Mod.Settings > 0;
        public bool HasPage => Links.Safe(Mod.Homepage) != null;
        public string Problem => Words.Sentence(Mod.Problem);
        public string About => Mod.About.Length > 0 ? Mod.About : "The mod says nothing about itself.";
        public string Spoken => string.Join(", ", new[] { Mod.Name, Line, State, Problem }.Where(s => s.Length > 0));
        public IEnumerable<string> Badges => new[] { (Mod.Code, "Code"), (Mod.Script, "Script"), (Mod.Content, "Content") }.Where(b => b.Item1).Select(b => b.Item2);
        public IEnumerable<Fact> Facts => new[]
        {
            new Fact("Needs", string.Join("\n", Mod.Requires)),
            new Fact("Needed by", string.Join("\n", Mod.NeededBy)),
            new Fact("What it is", Mod.Code ? "It contains a program (DLL) with full access to your PC." : Mod.Script ? "A script. It can change the game but not reach your files." : Mod.Content ? "Items, pictures and other game data, no code." : ""),
            new Fact("Tested with game build", Mod.Game),
            new Fact("License", Mod.License),
            new Fact("Size", Mod.Size > 0 ? Values.Size(Mod.Size) : "")
        }.Where(f => f.Text.Length > 0);
    }

    public partial class ModsScreen : Screen
    {
        readonly ObservableCollection<ModRow> rows = new ObservableCollection<ModRow>();

        public ModsScreen(MainWindow main) : base(main)
        {
            InitializeComponent();
            List.ItemsSource = rows;
        }

        public override Task Show()
        {
            var l = Main.Listing;
            // By name. keelctl gives the order in which they load, and that jumps when one is switched.
            var mods = l.Mods.OrderBy(m => m.Name, StringComparer.CurrentCultureIgnoreCase).ToList();
            // Rows stay the same objects, so that the selection and the keyboard focus stay where they are.
            foreach (var gone in rows.Where(r => mods.All(m => m.Id != r.Mod.Id)).ToList()) rows.Remove(gone);
            for (int i = 0; i < mods.Count; ++i)
            {
                int at = rows.ToList().FindIndex(r => r.Mod.Id == mods[i].Id);
                if (at < 0) rows.Insert(i, new ModRow(mods[i], l.Running, r => _ = Switch(r)));
                else
                {
                    rows.Move(at, i);
                    rows[i].Update(mods[i], l.Running);
                }
            }
            if (List.SelectedItem == null && rows.Count > 0) List.SelectedIndex = 0;
            Selected(this, null);

            bool any = rows.Count > 0;
            Nothing.Visibility = any ? Visibility.Collapsed : Visibility.Visible;
            List.Visibility = InstallButton.Visibility = any ? Visibility.Visible : Visibility.Collapsed;
            var trouble = string.Join("\n", new[] { l.SafeMode ? "Keel runs in safe mode: no mod is loaded until the game starts again." : "", l.Problem }.Where(s => s.Length > 0));
            TroubleText.Text = trouble;
            Trouble.Visibility = trouble.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
            return Task.CompletedTask;
        }

        public void Select(string id)
        {
            if (rows.FirstOrDefault(r => r.Mod.Id == id) is not ModRow row) return;
            List.SelectedItem = row;
            List.ScrollIntoView(row);
        }

        void Selected(object sender, SelectionChangedEventArgs? e)
        {
            var r = List.SelectedItem as ModRow;
            Details.DataContext = r;
            DetailsPanel.Visibility = r == null ? Visibility.Collapsed : Visibility.Visible;
            DetailsColumn.Width = new GridLength(r == null ? 0 : 344);
        }

        async void KeyInList(object sender, KeyEventArgs e)
        {
            if (e.Key != Key.Space || e.IsRepeat || List.SelectedItem is not ModRow r) return;
            e.Handled = true;
            await Switch(r);
        }
        async Task Switch(ModRow r)
        {
            bool on = !r.Mod.Enabled;
            var others = Main.Listing.Mods.Where(m => m.Enabled && r.Mod.NeededBy.Contains(m.Id)).Select(m => m.Name).ToList();
            await Task.Yield(); // the switch finishes its own move first
            bool sure = on || others.Count == 0 || Main.Ask($"Switch {r.Mod.Name} off?", $"{string.Join(", ", others)} will not run without it.", "Switch it off");
            if (sure) await Main.Work(on ? "Switching on" : "Switching off", async () =>
            {
                var before = Main.Listing.Mods;
                var said = await Ctl.Switch(r.Mod.Id, on);
                await Main.Refresh();
                // The row shows the rest. Worth a message is only what happened besides: another mod went on with it, or it cannot run.
                if (Main.Listing.Mods.Any(m => m.Id != r.Mod.Id && before.Any(b => b.Id == m.Id && b.Enabled != m.Enabled)) || on && r.HasProblem) Main.Say(said);
            });
            r.Update(r.Mod, Main.Listing.Running); // back to what it is, if it did not work
        }
        string NameOf(string id) => Main.Listing.Mods.FirstOrDefault(m => m.Id == id)?.Name ?? id;

        ModRow? Current => List.SelectedItem as ModRow;

        async void Install(object sender, RoutedEventArgs e)
        {
            var d = new OpenFileDialog
            {
                Title = "Choose the archive of a mod",
                Filter = "Mod archives (*.zip, *.7z, *.rar)|*.zip;*.7z;*.rar|All files|*.*",
                Multiselect = true
            };
            if (d.ShowDialog(Main) == true) await Main.Install(d.FileNames);
        }
        async void OpenSettings(object sender, RoutedEventArgs e)
        {
            if (Current is ModRow r) await Main.Work("Loading", () => Main.Open(new SettingsScreen(Main, r.Mod)));
        }
        void OpenPage(object sender, RoutedEventArgs e)
        {
            if (Current is ModRow r) Main.Browse(r.Mod.Homepage);
        }
        void OpenFolder(object sender, RoutedEventArgs e)
        {
            if (Current is ModRow r) Main.OpenFolder(Path.Combine(Main.Listing.Root, "mods", r.Mod.Id));
        }
        async void Remove(object sender, RoutedEventArgs e)
        {
            if (Current is not ModRow r) return;
            var text = "Your settings for it are kept, in case you install it again.";
            if (r.Mod.Content) text += "\n\nItems this mod adds disappear from your game at the next save. A backup of your saves lets you go back; you can make one on the Saves page.";
            if (r.Mod.NeededBy.Count > 0) text = $"{string.Join(", ", r.Mod.NeededBy.Select(NameOf))} will not run without it.\n\n" + text;
            if (!Main.Ask($"Remove {r.Mod.Name}?", text, "Remove it", true)) return;
            await Main.Work("Removing " + r.Mod.Name, async () =>
            {
                await Ctl.Remove(r.Mod.Id);
                await Main.Refresh();
                Main.Say(r.Mod.Name + " was removed.", Tone.Good);
            });
        }
    }
}
