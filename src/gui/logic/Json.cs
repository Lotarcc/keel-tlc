using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Web.Script.Serialization;

namespace Keel.Manager
{
    /// <summary>
    /// One value of a JSON text. Reading never fails: what is missing or of another kind comes back empty, so an older or
    /// newer keelctl with a field less or more does not break the window.
    /// </summary>
    public readonly struct Json
    {
        readonly object? value;
        Json(object? v) => value = v;

        /// <exception cref="FormatException">The text is not JSON.</exception>
        public static Json Parse(string text)
        {
            try
            {
                return new Json(new JavaScriptSerializer { MaxJsonLength = 64 << 20, RecursionLimit = 64 }.DeserializeObject(text));
            }
            catch (Exception e) when (e is ArgumentException || e is InvalidOperationException)
            {
                throw new FormatException("not valid JSON", e);
            }
        }

        public Json this[string key] => value is IDictionary<string, object> d && d.TryGetValue(key, out var v) ? new Json(v) : default;
        public bool Exists => value != null;
        public IEnumerable<Json> Items => value is IEnumerable l && !(value is string) && !(value is IDictionary<string, object>)
            ? l.Cast<object?>().Select(x => new Json(x))
            : Enumerable.Empty<Json>();
        public string Text => value switch
        {
            null => "",
            string s => s,
            bool b => b ? "true" : "false",
            IFormattable f => f.ToString(null, CultureInfo.InvariantCulture),
            _ => ""
        };
        public bool Flag => value is bool b && b;
        public double Number => value switch
        {
            int i => i,
            long l => l,
            decimal m => (double)m,
            double d => d,
            _ => 0
        };
        public IReadOnlyList<string> Texts => Items.Select(x => x.Text).Where(x => x.Length > 0).ToList();
    }
}
