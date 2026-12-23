using System;
using System.Collections.Generic;
using System.ComponentModel;

namespace Keel.Manager
{
    /// <summary>
    /// One setting while it is being edited. Whatever is typed becomes a proper value or is dropped; Changed is raised once for each
    /// value that has to be saved.
    /// </summary>
    public sealed class SettingRow : INotifyPropertyChanged
    {
        public SettingRow(Setting s)
        {
            Setting = s;
            value = s.Value;
        }
        public Setting Setting { get; }
        public event PropertyChangedEventHandler? PropertyChanged;
        public event Action<SettingRow>? Changed;

        string value;
        public string Value
        {
            get => value;
            set
            {
                var v = Proper(value);
                if (v != null && !Values.Same(Setting, v, this.value))
                {
                    this.value = v;
                    Changed?.Invoke(this);
                }
                Tell(); // also when it was refused, so that the box shows the old value again
            }
        }
        string? Proper(string v)
        {
            switch (Setting.Kind)
            {
                case Kind.Number: return Values.TryNumber(v, out var d) ? Values.Number(Values.Fit(Setting, d)) : null;
                case Kind.Color: return Values.Color(v);
                case Kind.Text: return v.Replace("\r", " ").Replace("\n", " ").Trim();
                default: return v.Length > 0 ? v : null;
            }
        }

        /// <summary>Takes a value that is stored already.</summary>
        public void Load(string v)
        {
            value = v;
            Tell();
        }

        public bool IsDefault => Values.Same(Setting, value, Setting.Default);
        public string DefaultText => "Default: " + (Setting.Kind switch
        {
            Kind.Toggle => Setting.Default == "true" ? "on" : "off",
            Kind.Key => Keys.Show(Setting.Default),
            Kind.Text when Setting.Default.Length == 0 => "empty",
            _ => Setting.Default
        });
        public string Spoken => Setting.Name + (Setting.About.Length > 0 ? ". " + Setting.About : "");

        public bool On
        {
            get => value == "true";
            set => Value = value ? "true" : "false";
        }

        public double Number
        {
            get => Values.TryNumber(value, out var d) ? d : 0;
            set => Value = Values.Number(value);
        }
        double Range => Setting.Max - Setting.Min;
        public double SmallStep => Setting.Step > 0 ? Setting.Step : Range / 100;
        public double LargeStep => Math.Max(SmallStep, Range / 10);
        public bool Snaps => Setting.Step > 0;

        /// <summary>The colour without its #, for the box; Red, Green and Blue are 0 to 255.</summary>
        public double Red
        {
            get => Part(0);
            set => Part(0, value);
        }
        public double Green
        {
            get => Part(1);
            set => Part(1, value);
        }
        public double Blue
        {
            get => Part(2);
            set => Part(2, value);
        }
        /// <summary>#RRGGBB, never with transparency: what the preview shows.</summary>
        public string Opaque => (Values.Color(value) ?? "#000000").Substring(0, 7);
        double Part(int i) => Convert.ToInt32(Opaque.Substring(1 + i * 2, 2), 16);
        void Part(int i, double d)
        {
            var c = Values.Color(value) ?? "#000000";
            Value = c.Substring(0, 1 + i * 2) + ((int)Math.Max(0, Math.Min(255, Math.Round(d)))).ToString("X2") + c.Substring(3 + i * 2);
        }

        void Tell() => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(""));
    }

    public sealed record SettingGroup(string Name, IReadOnlyList<SettingRow> Rows);
}
