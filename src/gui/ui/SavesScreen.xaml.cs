using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;

namespace Keel.Manager
{
    public sealed record BackupRow(Backup Backup, string When)
    {
        public string About => Words.BackupKind(Backup.Kind) + "  \u00B7  " + Values.Count(Backup.Files, "file", "files") + ", " + Values.Size(Backup.Size);
        public string RestoreName => "Restore the backup from " + When;
    }

    public partial class SavesScreen : Screen
    {
        public SavesScreen(MainWindow main) : base(main) => InitializeComponent();

        public override async Task Show()
        {
            var now = DateTime.Now;
            var rows = (await Ctl.Backups()).Select(b => new BackupRow(b, Values.Time(b.Time) is DateTime t ? Values.Ago(t, now) : b.Name)).ToList();
            List.ItemsSource = rows;
            Nothing.Visibility = rows.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        }

        async void BackUp(object sender, RoutedEventArgs e) => await Main.Work("Copying your saves", async () =>
        {
            await Ctl.BackUp();
            await Show();
            Main.Say("Your saves are backed up.", Tone.Good);
        }, BackUpButton);

        async void Restore(object sender, RoutedEventArgs e)
        {
            var row = (BackupRow)((FrameworkElement)sender).DataContext;
            await Main.Work("Checking", Main.Refresh);
            if (Main.Listing.Running)
            {
                Main.Say("The game is running and would overwrite the restored saves. Save, close the game, then try again.", Tone.Bad);
                return;
            }
            if (!Main.Ask("Go back to these saves?",
                    $"The game will be as it was {(row.When.StartsWith("Today", StringComparison.Ordinal) || row.When.StartsWith("Yesterday", StringComparison.Ordinal) ? row.When.Substring(0, 1).ToLowerInvariant() + row.When.Substring(1) : "on " + row.When)}. What you played after that is replaced in all save slots.\n\nThe saves you have now are backed up first, so you can come back to them.\n\nAt the next start Steam Cloud may ask which saves to keep: choose the ones on this PC.",
                    "Restore", true)) return;
            await Main.Work("Restoring your saves", async () =>
            {
                Main.Restoring = true;
                try
                {
                    await Ctl.Restore(row.Backup.Name);
                }
                finally
                {
                    Main.Restoring = false;
                }
                await Show();
                Main.Say($"Your saves are back as they were: {row.When}.", Tone.Good);
            });
        }

        void OpenFolder(object sender, RoutedEventArgs e) => Main.OpenFolder(Path.Combine(Main.Listing.Root, "state", "saves"));
    }
}
