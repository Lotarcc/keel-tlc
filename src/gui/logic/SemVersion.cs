using System;
using System.Globalization;
using System.Linq;

namespace Keel.Manager
{
    /// <summary>1.2.3, 1.2 or 1, optionally with -beta.1 behind it: the same rules as src/common/manifest.cpp.</summary>
    public sealed class SemVersion : IComparable<SemVersion>
    {
        readonly int[] part = new int[3];
        public string Pre { get; private set; } = "";

        public static SemVersion? Parse(string s)
        {
            s = s.Trim();
            if (s.StartsWith("v", StringComparison.OrdinalIgnoreCase)) s = s.Substring(1);
            s = s.Split('+')[0];
            var v = new SemVersion();
            int dash = s.IndexOf('-');
            if (dash >= 0)
            {
                v.Pre = s.Substring(dash + 1);
                s = s.Substring(0, dash);
                if (v.Pre.Length == 0) return null;
            }
            var parts = s.Split('.');
            if (parts.Length > 3) return null;
            for (int i = 0; i < parts.Length; ++i)
                if (!int.TryParse(parts[i], NumberStyles.None, CultureInfo.InvariantCulture, out v.part[i])) return null;
            return v;
        }

        public int CompareTo(SemVersion? o)
        {
            if (o is null) return 1;
            for (int i = 0; i < 3; ++i)
                if (part[i] != o.part[i]) return part[i].CompareTo(o.part[i]);
            if (Pre.Length == 0 || o.Pre.Length == 0) return (Pre.Length == 0 ? 1 : 0) - (o.Pre.Length == 0 ? 1 : 0);
            string[] a = Words(Pre), b = Words(o.Pre);
            for (int i = 0; i < a.Length && i < b.Length; ++i)
            {
                bool p = long.TryParse(a[i], NumberStyles.None, CultureInfo.InvariantCulture, out var m);
                bool q = long.TryParse(b[i], NumberStyles.None, CultureInfo.InvariantCulture, out var n);
                int c = p && q ? m.CompareTo(n) : p != q ? (p ? -1 : 1) : string.CompareOrdinal(a[i], b[i]);
                if (c != 0) return Math.Sign(c);
            }
            return a.Length.CompareTo(b.Length);
        }
        static string[] Words(string s) => s.Split('.').Where(x => x.Length > 0).ToArray();

        public override string ToString() => string.Join(".", part) + (Pre.Length > 0 ? "-" + Pre : "");
    }
}
