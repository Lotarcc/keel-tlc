using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using Microsoft.Win32;

namespace Keel.Manager
{
    /// <summary>Dark and light as set in Windows, and Windows' own colours in high contrast.</summary>
    static class Theme
    {
        static readonly Dictionary<string, (string Dark, string Light)> Colors = new Dictionary<string, (string, string)>
        {
            ["Back"] = ("#191B1E", "#F8F8F7"),
            ["Side"] = ("#121416", "#EDEDEB"),
            ["Card"] = ("#212428", "#FFFFFF"),
            ["Field"] = ("#141618", "#FFFFFF"),
            ["Hover"] = ("#24282C", "#ECECE9"),
            ["Selected"] = ("#2C3136", "#E2E2DE"),
            ["Line"] = ("#30353A", "#DCDBD7"),
            ["Edge"] = ("#6F777F", "#84837D"),
            ["Ink"] = ("#ECEDEE", "#1B1C1E"),
            ["Muted"] = ("#A5ABB2", "#595C61"),
            ["Accent"] = ("#E8A33D", "#E8A33D"),
            ["AccentHover"] = ("#F0B25A", "#F0B25A"),
            ["AccentPress"] = ("#CF8E2C", "#CF8E2C"),
            ["AccentEdge"] = ("#E8A33D", "#A66B10"),
            ["AccentInk"] = ("#F0B55E", "#7D4E00"),
            ["OnAccent"] = ("#1B1608", "#1B1608"),
            ["Bad"] = ("#F48C80", "#A8261B"),
            ["BadBack"] = ("#38221F", "#FBE9E7"),
            ["Good"] = ("#82C993", "#1D7239")
        };

        public static bool WindowsIsDark => Registry.GetValue(@"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize", "AppsUseLightTheme", 1) is int i && i == 0;
        static bool dark;

        public static void Follow()
        {
            Apply(WindowsIsDark);
            SystemEvents.UserPreferenceChanged += (s, e) => Application.Current?.Dispatcher.BeginInvoke(new Action(() => Apply(WindowsIsDark)));
        }

        public static void Apply(bool toDark)
        {
            dark = toDark;
            var r = Application.Current.Resources;
            foreach (var c in Colors)
            {
                var b = new SolidColorBrush(SystemParameters.HighContrast ? Contrast(c.Key) : (Color)ColorConverter.ConvertFromString(dark ? c.Value.Dark : c.Value.Light));
                b.Freeze();
                r[c.Key] = b;
            }
            foreach (Window w in Application.Current.Windows) TitleBar(w);
        }

        static Color Contrast(string name) => name switch
        {
            "Accent" or "AccentHover" or "AccentPress" or "AccentEdge" => SystemColors.HighlightColor,
            "OnAccent" => SystemColors.HighlightTextColor,
            "AccentInk" => SystemColors.HotTrackColor,
            "Ink" or "Muted" or "Edge" or "Line" or "Bad" or "Good" => SystemColors.WindowTextColor,
            _ => SystemColors.WindowColor
        };

        /// <summary>The title bar is drawn by Windows and has to be told.</summary>
        public static void TitleBar(Window w)
        {
            var h = new WindowInteropHelper(w).Handle;
            int on = dark ? 1 : 0;
            if (h != IntPtr.Zero && DwmSetWindowAttribute(h, 20, ref on, sizeof(int)) != 0) DwmSetWindowAttribute(h, 19, ref on, sizeof(int)); // 19 before Windows 10 2004
        }
        [DllImport("dwmapi.dll")]
        static extern int DwmSetWindowAttribute(IntPtr window, int what, ref int value, int size);
    }
}
