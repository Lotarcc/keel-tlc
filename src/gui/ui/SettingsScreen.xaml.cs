using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace Keel.Manager
{
    /// <summary>The settings of one mod. There is no save button: a value is stored as soon as it is chosen.</summary>
    public partial class SettingsScreen : Screen
    {
        readonly Mod mod;
        List<SettingRow> rows = new List<SettingRow>();
        // A slider passes many values on its way; what it rests on is saved.
        readonly HashSet<SettingRow> waiting = new HashSet<SettingRow>();
        readonly DispatcherTimer rest = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(250) };

        public SettingsScreen(MainWindow main, Mod mod) : base(main)
        {
            this.mod = mod;
            InitializeComponent();
            Head.Text = mod.Name;
            Intro.Text = "Changes are saved at once. A running game takes them over right away, unless a setting says otherwise.";
            rest.Tick += async (s, e) => await Save();
            Unloaded += async (s, e) => await Save(); // left before the slider had rested
        }
        public override string Tab => "Mods";
        public override bool Unsaved
        {
            get
            {
                // Closing the window does not take the focus from a box, so what was typed there is not in its row yet.
                if (FocusManager.GetFocusedElement(FocusManager.GetFocusScope(this)) is TextBox box) box.GetBindingExpression(TextBox.TextProperty)?.UpdateSource();
                return waiting.Count > 0 || !saving.IsCompleted;
            }
        }

        /// <summary>Reads the values once: later ones could replace what is being typed.</summary>
        public override Task Show() => loading == null || loading.IsFaulted ? loading = Load() : loading;
        Task? loading;
        async Task Load()
        {
            rows = (await Ctl.Settings(mod.Id)).Select(s => new SettingRow(s)).ToList();
            foreach (var r in rows) r.Changed += Changed;
            Groups.ItemsSource = rows.GroupBy(r => r.Setting.Group).Select(g => new SettingGroup(g.Key.Length > 0 ? g.Key : "General", g.ToList())).ToList();
        }

        void Changed(SettingRow r)
        {
            waiting.Add(r);
            rest.Stop();
            rest.Start();
        }
        Task<bool> saving = Task.FromResult(true);
        /// <summary>Stores what is waiting. False if something could not be stored.</summary>
        public override Task<bool> Save() => saving = SaveAfter(saving);
        async Task<bool> SaveAfter(Task<bool> before)
        {
            rest.Stop();
            bool good = before.IsCompleted || await before;
            var now = waiting.ToList();
            waiting.Clear();
            foreach (var r in now)
                if (!await Main.Work("Saving", () => Ctl.Set(mod.Id, r.Setting.Key, r.Value)))
                {
                    if (IsLoaded) await Main.Work("Loading", Load); // show what is really stored
                    return false;
                }
            return good;
        }

        void EnterSaves(object sender, KeyEventArgs e)
        {
            if (e.Key == Key.Enter) ((TextBox)sender).GetBindingExpression(TextBox.TextProperty)?.UpdateSource();
        }

        async void ResetOne(object sender, RoutedEventArgs e)
        {
            if (((FrameworkElement)sender).DataContext is not SettingRow r) return;
            waiting.Remove(r);
            if (await Main.Work("Resetting", () => Ctl.Reset(mod.Id, r.Setting.Key))) r.Load(r.Setting.Default);
        }
        async void ResetEverything(object sender, RoutedEventArgs e)
        {
            var changed = rows.Where(r => !r.IsDefault).ToList();
            if (changed.Count == 0)
            {
                Main.Say("Everything is at its default already.");
                return;
            }
            if (!Main.Ask("Reset all settings?", $"{Values.Count(changed.Count, "setting", "settings")} of {mod.Name} will go back to what the mod came with: {string.Join(", ", changed.Select(r => r.Setting.Name))}.", "Reset them", true)) return;
            waiting.Clear();
            await Main.Work("Resetting", async () =>
            {
                foreach (var r in changed)
                {
                    await Ctl.Reset(mod.Id, r.Setting.Key);
                    r.Load(r.Setting.Default);
                }
                Main.Say("All settings are back at their defaults.", Tone.Good);
            }, ResetAll);
        }

        async void Back(object sender, RoutedEventArgs e) => await Main.Work("Loading", async () =>
        {
            await Save();
            var mods = new ModsScreen(Main);
            await Main.Open(mods);
            mods.Select(mod.Id);
        });
    }
}
