using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Windows;

namespace Keel.Manager
{
    static class Program
    {
        public static string Version => typeof(Program).Assembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>().InformationalVersion;

        /// <summary>
        /// Without anything on the command line for players. For developers: --screenshots &lt;folder&gt; draws every page into files and
        /// ends, --data &lt;folder&gt; keeps the manager's own files somewhere else.
        /// </summary>
        [STAThread]
        static int Main(string[] args)
        {
            string? After(string name) => args.SkipWhile(a => a != name).Skip(1).FirstOrDefault();
            string? shots = After("--screenshots"), data = After("--data");
            var folder = AppDomain.CurrentDomain.BaseDirectory;
            if (shots == null && data == null && ShowOther()) return 0;
            KeelZip.TryDelete(Path.Combine(folder, "KeelManager.exe.old")); // left by an update of itself

            var app = new Application { ShutdownMode = ShutdownMode.OnMainWindowClose };
            app.Resources.MergedDictionaries.Add(new ResourceDictionary { Source = new Uri("/KeelManager;component/ui/Styles.xaml", UriKind.Relative) });
            Theme.Follow();
            var options = new Options(data ?? Options.DefaultFolder);
            try
            {
                Directory.Delete(Path.Combine(options.Folder, "downloads"), true); // of a download that was cut off
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException)
            {
                // usually there is none
            }
            var window = new MainWindow(new Keelctl(folder) { Game = options.Game }, options, new Web(Path.Combine(options.Folder, "releases"), Version));
            app.DispatcherUnhandledException += (s, e) =>
            {
                if (shots != null) return; // a developer wants to see it
                window.Say("Something went wrong in the manager: " + e.Exception.Message, Tone.Bad);
                e.Handled = true;
            };
            if (shots != null) Screenshots.Take(window, shots);
            else window.Show();
            return app.Run();
        }

        /// <summary>A second start brings the open window to the front.</summary>
        static bool ShowOther()
        {
            using var me = Process.GetCurrentProcess();
            foreach (var p in Process.GetProcessesByName(me.ProcessName))
                using (p)
                {
                    if (p.Id == me.Id || p.SessionId != me.SessionId || p.MainWindowHandle == IntPtr.Zero) continue;
                    if (IsIconic(p.MainWindowHandle)) ShowWindow(p.MainWindowHandle, 9);
                    SetForegroundWindow(p.MainWindowHandle);
                    return true;
                }
            return false;
        }
        [DllImport("user32.dll")]
        static extern bool SetForegroundWindow(IntPtr window);
        [DllImport("user32.dll")]
        static extern bool IsIconic(IntPtr window);
        [DllImport("user32.dll")]
        static extern bool ShowWindow(IntPtr window, int how);
    }
}
