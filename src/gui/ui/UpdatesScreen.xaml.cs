using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;

namespace Keel.Manager
{
    public sealed class UpdateRow : INotifyPropertyChanged
    {
        public UpdateRow(string id, string name, string installed, UpdateSource source, bool code)
        {
            (Id, Name, Installed, Source, Code) = (id, name, installed, source, code);
            State = source.CanCheck ? "Looking\u2026" : $"{Have} Look at its page for a newer one; Keel does not ask Nexus Mods.";
        }
        public string Id { get; }
        public string Name { get; }
        public string Installed { get; }
        public UpdateSource Source { get; }
        public bool Code { get; }
        public Release? Release { get; private set; }
        public string State { get; private set; }
        public bool Failed { get; private set; }
        string Have => Installed.Length > 0 ? $"You have {Installed}." : "The mod does not say its version.";

        public void Found(Release? r)
        {
            (Release, Failed) = (r, false);
            State = r == null ? $"{Have} There is nothing newer."
                : $"{r.Version} is available{(Values.Time(r.Published) is DateTime t ? ", from " + t.ToString("d MMMM yyyy", System.Globalization.CultureInfo.InvariantCulture) : "")}. {Have}"
                  + (r.Archive != null ? "" : " It has no archive that can be installed from here; get it from its page.");
            Tell();
        }
        public void Fail(string why)
        {
            (Release, Failed, State) = (null, true, why);
            Tell();
        }
        public bool CanUpdate => Release?.Archive != null;
        public string Notes => Release?.Notes ?? "";
        public bool HasNotes => Notes.Length > 0;
        public string Page => Release != null && Links.Safe(Release.Page) is string p && Web.Allowed(new Uri(p)) ? p : Source.Page;
        public string PageText => Release != null ? "Release page" : Source.SiteName;
        public string PageName => $"{PageText} of {Name}";
        public string UpdateName => $"Update {Name} to {Release?.Version}";

        public event PropertyChangedEventHandler? PropertyChanged;
        void Tell() => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(""));
    }

    public partial class UpdatesScreen : Screen
    {
        public const string KeelSource = "github:Lotarcc/keel-tlc";
        List<UpdateRow> rows = new List<UpdateRow>();
        CancellationTokenSource stop = new CancellationTokenSource();

        public UpdatesScreen(MainWindow main) : base(main)
        {
            InitializeComponent();
            Unloaded += (s, e) => stop.Cancel();
        }

        public override Task Show()
        {
            var mods = Main.Listing.Mods.Select(m => (mod: m, source: UpdateSource.Parse(m.Update))).ToList();
            rows = new[] { new UpdateRow("Keel", "Keel", Main.Listing.Keel, UpdateSource.Parse(KeelSource)!, true) }
                .Concat(mods.Where(m => m.source != null).Select(m => new UpdateRow(m.mod.Id, m.mod.Name, m.mod.Version, m.source!, m.mod.Code))).ToList();

            bool on = Main.Options.Online;
            Offline.Visibility = on ? Visibility.Collapsed : Visibility.Visible;
            OnlinePart.Visibility = CheckButton.Visibility = on ? Visibility.Visible : Visibility.Collapsed;
            Projects.Text = string.Join("\n", rows.Where(r => r.Source.CanCheck).Select(r => $"{r.Source.Id} ({r.Name})"));
            List.ItemsSource = rows;
            var silent = mods.Where(m => m.source == null).Select(m => m.mod.Name).ToList();
            Silent.Text = silent.Count == 0 ? "" : $"{string.Join(", ", silent)}: no place for updates is given. Look where you got {(silent.Count == 1 ? "it" : "them")} from.";
            return on ? Look(false) : Task.CompletedTask;
        }

        async Task Look(bool now)
        {
            // Two projects may share a repository; one after the other, the second finds the answer in the cache.
            foreach (var r in rows.Where(r => r.Source.CanCheck).ToList())
                try
                {
                    r.Found(await Main.Web.Latest(r.Source, r.Id, r.Installed, now, stop.Token));
                }
                catch (KeelException e)
                {
                    r.Fail(e.Message);
                }
            List.ItemsSource = rows.OrderBy(r => r.Release == null).ToList(); // what is new first
            Asked.Text = Main.Web.LastAsked() is DateTime t ? "GitHub was last asked: " + Values.Ago(t, DateTime.Now) + "." : "";
        }

        async void CheckNow(object sender, RoutedEventArgs e) => await Main.Work("Asking GitHub", () => Look(true), CheckButton);
        async void Allow(object sender, RoutedEventArgs e) => await Choose(true);
        async void Forbid(object sender, RoutedEventArgs e) => await Choose(false);
        Task Choose(bool online) => Main.Work(online ? "Asking GitHub" : "Saving", async () =>
        {
            Main.Options.Online = online;
            Main.Options.Save();
            if (!online)
            {
                stop.Cancel();
                stop = new CancellationTokenSource();
            }
            await Show();
        });

        void OpenPage(object sender, RoutedEventArgs e) => Main.Browse(((UpdateRow)((FrameworkElement)sender).DataContext).Page);

        async void Update(object sender, RoutedEventArgs e)
        {
            var r = (UpdateRow)((FrameworkElement)sender).DataContext;
            if (r.Release is not Release release || !Main.Options.Online) return;
            if (r.Id == "Keel" && Main.Listing.Running)
            {
                Main.Say("Close the game first, then update Keel.", Tone.Bad);
                return;
            }
            var folder = Path.Combine(Main.Options.Folder, "downloads", Guid.NewGuid().ToString("N"));
            await Main.Work("Updating " + r.Name, async () =>
            {
                try
                {
                    Main.Say($"Downloading {r.Name} {release.Version}\u2026", Tone.Busy);
                    var file = await Main.Web.Download(release, folder, new Progress<double>(Main.Progress), stop.Token);
                    Main.Say($"Installing {r.Name} {release.Version}\u2026", Tone.Busy);
                    bool keel = await Task.Run(() => KeelDownload.Look(file)) != null;
                    if (r.Id == "Keel" != keel) throw new KeelException($"The download is not {r.Name}. Nothing was installed. Look at the release page.");
                    if (keel)
                    {
                        await Main.InstallKeel(file);
                        return;
                    }
                    var done = await Main.InstallMods(file, r.Code ? r.Id : null);
                    if (done == null) return;
                    await Main.Refresh();
                    Main.Say(string.Join("\n", done), done.Any(d => d.Id == r.Id) && done.All(d => d.Warnings.Count == 0) ? Tone.Good : Tone.Info);
                }
                finally
                {
                    if (Directory.Exists(folder)) Directory.Delete(folder, true);
                }
            }, (UIElement)sender);
        }
    }
}
