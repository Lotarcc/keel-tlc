using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace Keel.Manager
{
    /// <summary>Draws every page in both themes into files, for looking them through and for the documentation. Shows whatever the keelctl next to this program says.</summary>
    static class Screenshots
    {
        const double Scale = 1.5;

        public static void Take(MainWindow w, string folder)
        {
            // Off the screen, but shown: only then lists build their rows.
            w.WindowStartupLocation = WindowStartupLocation.Manual;
            (w.Left, w.Top, w.ShowInTaskbar, w.ShowActivated) = (-20000, -20000, false, false);
            Directory.CreateDirectory(folder);
            System.Windows.Media.TextOptions.SetTextFormattingMode(w, TextFormattingMode.Ideal); // letters sit right at any size, not only at the screen's
            w.Show();
            w.Dispatcher.BeginInvoke(new Action(() => Run(w, folder)));
        }

        static async void Run(MainWindow w, string folder)
        {
            await w.Start();
            foreach (var dark in new[] { true, false })
            {
                Theme.Apply(dark);
                async Task Shot(string name, FrameworkElement? what = null)
                {
                    await w.Dispatcher.InvokeAsync(() => { }, DispatcherPriority.ApplicationIdle);
                    Save(what ?? w.Root, Path.Combine(folder, $"{name}-{(dark ? "dark" : "light")}.png"));
                }

                if (!w.Place.Installed)
                {
                    await Shot("welcome");
                    continue;
                }
                await w.Open(new ModsScreen(w));
                await Shot("mods");
                (w.Width, w.Height) = (w.MinWidth, w.MinHeight);
                await Shot("mods-smallest");
                (w.Width, w.Height) = (1080, 720);
                foreach (var m in w.Listing.Mods.Where(m => m.Problem.Length > 0).Take(1))
                {
                    ((ModsScreen)w.Stage.Content).Select(m.Id);
                    await Shot("mods-problem");
                }
                foreach (var m in w.Listing.Mods.Where(m => m.Settings > 0).Take(1))
                {
                    await w.Open(new SettingsScreen(w, m));
                    await Shot("settings");
                }
                if (w.Listing.Mods.Count == 0) continue; // the pages without a mod are the same
                await w.Open(new ProfilesScreen(w));
                await Shot("profiles");
                await w.Open(new SavesScreen(w));
                await Shot("saves");
                bool online = w.Options.Online;
                foreach (var on in online ? new[] { true, false } : new[] { false }) // never asks the network because of a picture
                {
                    w.Options.Online = on;
                    await w.Open(new UpdatesScreen(w));
                    await Shot(on ? "updates" : "updates-offline");
                }
                w.Options.Online = online;
                await w.Open(new HelpScreen(w));
                await Shot("help");
                w.Say("The report is ready: keel-report.zip.", Tone.Good, "Show it", () => { });
                await Shot("message");
                w.CloseNotice();
                var ask = new AskWindow("This mod contains a program", "Example.zip contains a DLL. That is an ordinary program: it runs with the game and can do everything you can do on this PC.\n\nInstall it only if you trust the person who made it and the place you got it from.", "Install it", true)
                { WindowStartupLocation = WindowStartupLocation.Manual, Left = -20000, Top = -20000, ShowActivated = false };
                ask.Show();
                await Shot("question", ask.Root);
                ask.Close();
            }
            w.Close();
        }

        static void Save(FrameworkElement e, string file)
        {
            var b = new RenderTargetBitmap((int)Math.Ceiling(e.ActualWidth * Scale), (int)Math.Ceiling(e.ActualHeight * Scale), 96 * Scale, 96 * Scale, PixelFormats.Pbgra32);
            b.Render(e);
            var png = new PngBitmapEncoder();
            png.Frames.Add(BitmapFrame.Create(b));
            using var f = File.Create(file);
            png.Save(f);
        }
    }
}
