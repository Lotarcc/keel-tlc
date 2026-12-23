using System.Collections.Generic;
using System.Linq;

namespace Keel.Manager
{
    // What keelctl says, as plain values.

    public sealed record Mod(string Id, string Name, string Version, string Author, string About, string Homepage, string License,
        string Update, string Game, bool Enabled, string State, string Problem, bool Code, bool Script, bool Content, int Settings,
        IReadOnlyList<string> Requires, IReadOnlyList<string> NeededBy, long Size)
    {
        public static Mod Read(Json j) => new Mod(j["id"].Text, Or(j["name"].Text, j["id"].Text), j["version"].Text, j["author"].Text,
            j["about"].Text, j["homepage"].Text, j["license"].Text, j["update"].Text, j["game"].Text, j["enabled"].Flag,
            j["state"].Text, j["problem"].Text, j["code"].Flag, j["script"].Flag, j["content"].Flag || j["paks"].Flag,
            (int)j["settings"].Number, j["requires"].Texts, j["needed_by"].Texts, (long)j["size"].Number);
        static string Or(string a, string b) => a.Length > 0 ? a : b;
    }

    public sealed record Listing(string Root, string Keel, bool Running, string Build, bool SafeMode, string Problem, IReadOnlyList<Mod> Mods)
    {
        public static readonly Listing Empty = new Listing("", "", false, "", false, "", new Mod[0]);
        public static Listing Read(Json j) => new Listing(j["root"].Text, j["keel"].Text, j["running"].Flag, j["build"].Text,
            j["safe_mode"].Flag, j["problem"].Text, j["mods"].Items.Select(Mod.Read).Where(m => m.Id.Length > 0).ToList());
    }

    public sealed record Installed(string Id, string Name, string Version, string Previous, IReadOnlyList<string> Warnings)
    {
        /// <summary>An archive may hold several mods; then each has its own entry.</summary>
        public static IReadOnlyList<Installed> Read(Json j) => j["mods"].Items.Any() ? j["mods"].Items.Select(One).ToList() : new[] { One(j) };
        static Installed One(Json j) => new Installed(j["id"].Text, j["name"].Text.Length > 0 ? j["name"].Text : j["id"].Text,
            j["version"].Text, j["previous"].Text, j["warnings"].Texts);
        public override string ToString() => (Previous.Length > 0 && Previous != Version && Previous != "unknown"
            ? $"{Name} was updated from {Previous} to {Version}." : $"{Name} {Version}".Trim() + " is installed.") + string.Concat(Warnings.Select(w => "\n" + w));
    }

    /// <summary>A mod that was not installed yet because there are DLLs in it.</summary>
    public sealed record ModWithProgram(string Id, string Name, IReadOnlyList<string> Files)
    {
        public static ModWithProgram Read(Json j) => new ModWithProgram(j["id"].Text, j["name"].Text.Length > 0 ? j["name"].Text : j["id"].Text, j["files"].Texts);
        public override string ToString() => $"{Name} ({string.Join(", ", Files)})";
    }

    public enum Kind { Toggle, Number, Choice, Key, Color, Text }

    public sealed record Setting(string Key, Kind Kind, string Value, string Default, string Name, string About, string Group,
        double Min, double Max, double Step, IReadOnlyList<string> Choices, bool Restart)
    {
        public bool HasRange => Min < Max;
        public static Setting Read(Json j) => new Setting(j["key"].Text, KindOf(j["type"].Text), j["value"].Text, j["default"].Text,
            j["name"].Text.Length > 0 ? j["name"].Text : j["key"].Text, j["about"].Text, j["group"].Text, j["min"].Number,
            j["max"].Number, j["step"].Number, j["choices"].Texts, j["restart"].Flag);
        static Kind KindOf(string s) => s switch
        {
            "toggle" => Kind.Toggle,
            "number" => Kind.Number,
            "choice" => Kind.Choice,
            "key" => Kind.Key,
            "color" => Kind.Color,
            _ => Kind.Text
        };
    }

    public sealed record Backup(string Name, string Time, long Size, int Files, string Kind)
    {
        public static Backup Read(Json j) => new Backup(j["name"].Text, j["time"].Text, (long)j["size"].Number, (int)j["files"].Number, j["kind"].Text);
    }

    public sealed record Profile(string Name, IReadOnlyList<string> Mods)
    {
        public static Profile Read(Json j) => new Profile(j["name"].Text, j["mods"].Texts);
    }

    public sealed record Check(string Name, string Result, string Text, string Fix)
    {
        public static Check Read(Json j) => new Check(j["name"].Text, j["result"].Text, j["text"].Text, j["fix"].Text);
    }

    /// <summary>Where the game is. Game is the folder called Voyage in the store's library.</summary>
    public sealed record Place(string Game, string Root, bool Installed, string Store)
    {
        public static readonly Place None = new Place("", "", false, "");
        public bool Found => Game.Length > 0;
        public static Place Read(Json j) => new Place(j["game"].Text, j["root"].Text, j["installed"].Flag, j["store"].Text);
    }
}

namespace System.Runtime.CompilerServices
{
    /// <summary>Records need this name; .NET Framework does not have it.</summary>
    static class IsExternalInit
    {
    }
}
