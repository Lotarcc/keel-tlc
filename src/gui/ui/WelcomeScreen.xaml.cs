using System.Threading.Tasks;
using System.Windows;
using Microsoft.Win32;

namespace Keel.Manager
{
    /// <summary>Instead of all other pages while the game or Keel is missing.</summary>
    public partial class WelcomeScreen : Screen
    {
        public WelcomeScreen(MainWindow main) : base(main) => InitializeComponent();
        public override string Tab => "";

        public override Task Show()
        {
            bool found = Main.Place.Found;
            GameMark.Text = found ? "\u2713" : "1";
            GameText.Text = found ? "Found in " + Main.Place.Game
                : Ctl.Exe == null ? "keelctl.exe is missing next to KeelManager.exe. Unpack the whole download of the manager into one folder, then start it from there. If Keel's command line is in the game already, choose the game's folder: right-click the game in Steam, then Manage, Browse local files."
                : "The game was not found. Choose its folder: in Steam, right-click the game, then Manage, Browse local files.";
            FolderButton.Content = found ? "Use another folder\u2026" : "Choose the folder\u2026";
            FolderButton.Style = found ? (Style)FindResource(typeof(System.Windows.Controls.Button)) : (Style)FindResource("Primary");
            ZipButton.Style = found ? (Style)FindResource("Primary") : (Style)FindResource(typeof(System.Windows.Controls.Button));
            ZipButton.IsEnabled = found;
            return Task.CompletedTask;
        }

        async void ChooseFolder(object sender, RoutedEventArgs e)
        {
            if (FolderDialog.Show(Main, "Choose the game's folder, called Voyage") is string f) await Main.Work("Looking at the folder", () => Main.UseGame(f));
        }
        async void ChooseZip(object sender, RoutedEventArgs e)
        {
            var d = new OpenFileDialog { Title = "Choose the Keel download", Filter = "Keel download (*.zip)|*.zip" };
            if (d.ShowDialog(Main) == true) await Main.Install(d.FileName);
        }
        void OpenDownload(object sender, RoutedEventArgs e) => Main.Browse("https://github.com/Lotarcc/keel-tlc/releases");
        async void Again(object sender, RoutedEventArgs e) => await Main.Start();
    }
}
