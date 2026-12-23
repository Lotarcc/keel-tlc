using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using Microsoft.Win32;

namespace Keel.Manager
{
    public sealed record ProfileRow(string Name, string Mods, bool Active)
    {
        public bool CanUse => !Active;
        public string UseName => "Use " + Name;
        public string DeleteName => "Delete " + Name;
    }

    public partial class ProfilesScreen : Screen
    {
        const string Files = "Keel profile (*.ini)|*.ini|All files|*.*";
        ProfileRow[] rows = new ProfileRow[0];

        public ProfilesScreen(MainWindow main) : base(main) => InitializeComponent();

        public override async Task Show()
        {
            var (active, all) = await Ctl.Profiles();
            string NameOf(string id) => Main.Listing.Mods.FirstOrDefault(m => m.Id.Equals(id, StringComparison.OrdinalIgnoreCase)) is Mod m ? m.Name : id + " (not installed)";
            string Of(int n, string names) => n == 0 ? "No mods" : Values.Count(n, "mod", "mods") + ": " + names;
            rows = all.Select(p => new ProfileRow(p.Name, Of(p.Mods.Count, string.Join(", ", p.Mods.Select(NameOf))), p.Name == active)).ToArray();
            List.ItemsSource = rows;
            Nothing.Visibility = rows.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
            var on = Main.Listing.Mods.Where(m => m.Enabled).Select(m => m.Name).ToList();
            Now.Text = Of(on.Count, string.Join(", ", on));
        }

        void Typed(object sender, TextChangedEventArgs e) => SaveButton.IsEnabled = NewName.Text.Trim().Length > 0;
        void Enter(object sender, KeyEventArgs e)
        {
            if (e.Key == Key.Enter && SaveButton.IsEnabled) Save(sender, e);
        }

        async void Save(object sender, RoutedEventArgs e)
        {
            var name = NewName.Text.Trim();
            if (rows.Any(r => r.Name.Equals(name, StringComparison.OrdinalIgnoreCase))
                && !Main.Ask($"Replace {name}?", "There is a profile with this name already. It will hold the mods that are on now.", "Replace it")) return;
            await Do("Saving", "save", name, $"The profile {name} is saved.");
            NewName.Text = "";
        }
        async void Use(object sender, RoutedEventArgs e)
        {
            var name = ((ProfileRow)((FrameworkElement)sender).DataContext).Name;
            await Do("Switching mods", "use", name, $"{name} is in use.");
        }
        async void Delete(object sender, RoutedEventArgs e)
        {
            var name = ((ProfileRow)((FrameworkElement)sender).DataContext).Name;
            if (Main.Ask($"Delete {name}?", "Only the list is deleted. The mods stay installed and on or off as they are.", "Delete it", true))
                await Do("Deleting", "delete", name, $"The profile {name} is deleted.");
        }
        async void Export(object sender, RoutedEventArgs e)
        {
            var d = new SaveFileDialog { Title = "Export the mods that are on", Filter = Files, FileName = "Keel profile.ini" };
            if (d.ShowDialog(Main) == true) await Do("Exporting", "export", d.FileName, "Saved as " + Path.GetFileName(d.FileName) + ".");
        }
        async void Import(object sender, RoutedEventArgs e)
        {
            var d = new OpenFileDialog { Title = "Import a profile", Filter = Files };
            if (d.ShowDialog(Main) == true) await Do("Importing", "import", d.FileName, "");
        }

        Task Do(string what, string verb, string argument, string done) => Main.Work(what, async () =>
        {
            var (name, notes) = await Ctl.ProfileDo(verb, argument);
            await Main.Refresh();
            if (verb == "import") done = $"Imported as {name}. Click Use to switch to it.";
            if (verb == "use" && Main.Listing.Mods.Any(m => m.State == "restart")) done += " Restart the game to apply all of it.";
            Main.Say(string.Join("\n", new[] { done }.Concat(notes)), notes.Count > 0 ? Tone.Info : Tone.Good);
        });
    }
}
