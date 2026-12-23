using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using Microsoft.Win32;

namespace Keel.Manager
{
    public partial class HelpScreen : Screen
    {
        public HelpScreen(MainWindow main) : base(main)
        {
            InitializeComponent();
            About.Text = $"Keel {main.Listing.Keel}, manager {Program.Version}. Free and open source under the MIT license.\n"
                         + "Keel is unofficial and not affiliated with or endorsed by Channel37 Ltd or Epic Games. The Last Caretaker is a trademark of Channel37 Ltd.";
        }

        public override async Task Show()
        {
            // What needs attention first.
            var checks = (await Ctl.Doctor()).OrderBy(c => c.Result == "problem" ? 0 : c.Result == "warning" ? 1 : 2).ToList();
            List.ItemsSource = checks;
            int bad = checks.Count(c => c.Result == "problem"), odd = checks.Count(c => c.Result == "warning");
            Sum.Text = bad + odd == 0 ? "Everything Keel can check looks right." : string.Join(" and ", new[]
            {
                bad > 0 ? Values.Count(bad, "problem", "problems") : "",
                odd > 0 ? Values.Count(odd, "thing to look at", "things to look at") : ""
            }.Where(s => s.Length > 0)) + ".";
        }

        async void Again(object sender, RoutedEventArgs e) => await Main.Work("Checking", Main.Refresh, AgainButton);

        async void Report(object sender, RoutedEventArgs e)
        {
            var d = new SaveFileDialog { Title = "Where to put the report", Filter = "Zip archive (*.zip)|*.zip", FileName = "keel-report.zip", InitialDirectory = Environment.GetFolderPath(Environment.SpecialFolder.Desktop) };
            if (d.ShowDialog(Main) != true) return;
            await Main.Work("Collecting", async () =>
            {
                var (file, notes) = await Ctl.Report(d.FileName);
                if (file.Length == 0) file = d.FileName;
                Main.Say("The report is ready: " + Path.GetFileName(file) + "." + string.Concat(notes.Select(n => "\n" + n)), notes.Count == 0 ? Tone.Good : Tone.Info, "Show it", () => Main.ShowFile(file));
            }, ReportButton);
        }

        void OpenLog(object sender, RoutedEventArgs e) => Main.OpenFile(Path.Combine(Main.Place.Root, "keel.log"));
        void OpenFolder(object sender, RoutedEventArgs e) => Main.OpenFolder(Path.Combine(Main.Place.Root, (string)((FrameworkElement)sender).Tag));
        void OpenGame(object sender, RoutedEventArgs e) => Main.OpenFolder(Main.Place.Game);
        void OpenProject(object sender, RoutedEventArgs e) => Main.Browse("https://github.com/Lotarcc/keel-tlc");
        async void OtherGame(object sender, RoutedEventArgs e)
        {
            if (FolderDialog.Show(Main, "Choose the game's folder, called Voyage") is string f) await Main.Work("Looking at the folder", () => Main.UseGame(f));
        }
    }
}
