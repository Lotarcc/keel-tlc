using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text.RegularExpressions;

namespace Keel.Manager
{
    /// <summary>Setting values as text, by the same rules as src/common/settings.cpp, and how to show them.</summary>
    public static class Values
    {
        static readonly CultureInfo Plain = CultureInfo.InvariantCulture;

        /// <summary>Takes 0.5 and 0,5.</summary>
        public static bool TryNumber(string s, out double d) =>
            double.TryParse(s.Trim().Replace(',', '.'), NumberStyles.Float, Plain, out d) && !double.IsNaN(d) && !double.IsInfinity(d);

        /// <summary>Inside the limits and on the nearest step.</summary>
        public static double Fit(Setting s, double d)
        {
            if (s.HasRange) d = Math.Min(s.Max, Math.Max(s.Min, d));
            if (s.Step <= 0) return d;
            d = s.Min + Math.Round((d - s.Min) / s.Step, MidpointRounding.AwayFromZero) * s.Step;
            if (s.HasRange && d > s.Max) d -= s.Step;
            return Math.Round(d, 9);
        }

        public static string Number(double d) => Math.Round(d, 9).ToString("0.#########", Plain);

        /// <summary>#RRGGBB or #RRGGBBAA, with or without the #; null if it is neither.</summary>
        public static string? Color(string s)
        {
            var m = Regex.Match(s.Trim(), "^#?([0-9a-fA-F]{6}(?:[0-9a-fA-F]{2})?)$");
            return m.Success ? "#" + m.Groups[1].Value.ToUpperInvariant() : null;
        }

        /// <summary>Two settings files may write the same thing differently: 1 and 1.0, true and yes are not a change.</summary>
        public static bool Same(Setting s, string a, string b) => s.Kind switch
        {
            Kind.Number => TryNumber(a, out var x) && TryNumber(b, out var y) && Math.Abs(x - y) < 1e-9,
            Kind.Color => Color(a) == Color(b),
            Kind.Text => a == b,
            _ => a.Equals(b, StringComparison.OrdinalIgnoreCase)
        };

        public static string Size(long bytes) => bytes switch
        {
            < 1 << 20 => Math.Max(1, (bytes + 1023) / 1024).ToString(Plain) + " KB",
            < 1 << 30 => (bytes / 1048576.0).ToString(bytes < 10 << 20 ? "0.0" : "0", Plain) + " MB",
            _ => (bytes / 1073741824.0).ToString("0.0", Plain) + " GB"
        };

        public static DateTime? Time(string s) => DateTime.TryParse(s, Plain, DateTimeStyles.AssumeLocal, out var t) ? t : null;

        /// <summary>"Today, 18:04", "Yesterday, 9:30", "12 December, 18:40", "3 May 2025, 10:00".</summary>
        public static string Ago(DateTime t, DateTime now)
        {
            var day = t.Date == now.Date ? "Today" : t.Date == now.Date.AddDays(-1) ? "Yesterday" : t.ToString(t.Year == now.Year ? "d MMMM" : "d MMMM yyyy", Plain);
            return day + ", " + t.ToString("H:mm", Plain);
        }

        public static string Count(int n, string one, string many) => n == 1 ? "1 " + one : n.ToString(Plain) + " " + many;
    }

    /// <summary>Keys by the names Unreal uses in settings, from Windows' virtual key codes.</summary>
    public static class Keys
    {
        static readonly string[] Digits = { "Zero", "One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight", "Nine" };
        static readonly Dictionary<int, string> Named = new Dictionary<int, string>
        {
            [0x08] = "BackSpace", [0x09] = "Tab", [0x0D] = "Enter", [0x13] = "Pause", [0x14] = "CapsLock", [0x1B] = "Escape", [0x20] = "SpaceBar",
            [0x21] = "PageUp", [0x22] = "PageDown", [0x23] = "End", [0x24] = "Home", [0x25] = "Left", [0x26] = "Up", [0x27] = "Right", [0x28] = "Down",
            [0x2D] = "Insert", [0x2E] = "Delete", [0x6A] = "Multiply", [0x6B] = "Add", [0x6D] = "Subtract", [0x6E] = "Decimal", [0x6F] = "Divide",
            [0x90] = "NumLock", [0x91] = "ScrollLock", [0xA0] = "LeftShift", [0xA1] = "RightShift", [0xA2] = "LeftControl", [0xA3] = "RightControl",
            [0xA4] = "LeftAlt", [0xA5] = "RightAlt", [0xBA] = "Semicolon", [0xBB] = "Equals", [0xBC] = "Comma", [0xBD] = "Hyphen", [0xBE] = "Period",
            [0xBF] = "Slash", [0xC0] = "Tilde", [0xDB] = "LeftBracket", [0xDC] = "Backslash", [0xDD] = "RightBracket", [0xDE] = "Apostrophe"
        };

        /// <summary>Null for a key the game has no name for.</summary>
        public static string? Name(int vk)
        {
            if (vk >= 'A' && vk <= 'Z') return ((char)vk).ToString();
            if (vk >= '0' && vk <= '9') return Digits[vk - '0'];
            if (vk >= 0x60 && vk <= 0x69) return "NumPad" + Digits[vk - 0x60];
            if (vk >= 0x70 && vk <= 0x7B) return "F" + (vk - 0x6F).ToString(CultureInfo.InvariantCulture);
            return Named.TryGetValue(vk, out var s) ? s : null;
        }

        /// <summary>"LeftMouseButton" as "Left mouse button", "Three" as "3".</summary>
        public static string Show(string name)
        {
            int d = Array.IndexOf(Digits, name);
            if (d >= 0) return d.ToString(CultureInfo.InvariantCulture);
            if (name == "BackSpace") return "Backspace";
            var words = Regex.Split(name, "(?<=[a-z])(?=[A-Z0-9])");
            return string.Join(" ", words.Select((w, i) => i == 0 ? w : w.ToLowerInvariant()));
        }
    }

    /// <summary>The few places where a name from keelctl becomes a sentence.</summary>
    public static class Words
    {
        public static string State(Mod m, bool running)
        {
            if (m.State == "restart" && running) return m.Enabled ? "On after a restart of the game" : "Off after a restart of the game";
            if (m.State == "stopped" && running) return "Stopped";
            if (m.State == "stopped" || m.Problem.Length > 0 && m.Enabled) return "Cannot run";
            return m.Enabled ? "On" : "Off";
        }

        /// <summary>keelctl and the loader say "needs X, which is off"; alone on a line it is a sentence.</summary>
        public static string Sentence(string s)
        {
            s = s.Trim();
            if (s.Length == 0) return s;
            // "main.lua:14: ..." starts with a name, and names stay as they are.
            var first = s.Split(' ')[0].TrimEnd(',', ':');
            return (first.All(char.IsLetter) ? char.ToUpperInvariant(s[0]) : s[0]) + s.Substring(1) + (char.IsLetterOrDigit(s[s.Length - 1]) || s[s.Length - 1] == ')' ? "." : "");
        }

        public static string BackupKind(string kind) => kind switch
        {
            "by-hand" => "Made by you",
            "before-mods-changed" => "Before a mod was switched off or removed",
            _ => "Automatic, at game start"
        };
    }

    public static class Links
    {
        /// <summary>A web address from a mod's files, or null. Anything else could start a program.</summary>
        public static string? Safe(string s) =>
            Uri.TryCreate(s, UriKind.Absolute, out var u) && (u.Scheme == Uri.UriSchemeHttps || u.Scheme == Uri.UriSchemeHttp) ? u.AbsoluteUri : null;
    }
}
