#include "cli.h"
#include "doctor.h"
#include "install.h"
#include "json.h"
#include "keel/version.h"
#include "mods.h"
#include "pack.h"
#include "profiles.h"
#include "report.h"
#include "util.h"
#include <algorithm>
#include <cstdio>

namespace manager {
static const char* HELP = R"(keelctl - the command line of Keel, the mod loader for The Last Caretaker

Mods
  list                                what is installed, and what state it is in
  install <archive or folder>         zip, 7z, rar or tar; replaces an older version and keeps your settings
  remove <mod>                        your settings stay
  enable <mod>, disable <mod>
  settings <mod> [key [value | --default]]
  profile                             saved lists of the mods that are on
  profile save|use|delete <name>
  profile export <file>, profile import <file>

Saves
  saves                               the copies Keel made
  saves backup                        make one now
  saves restore <name>                close the game first

When something is wrong
  doctor                              looks for the usual troubles
  report [file.zip]                   log and state for a bug report, without your name in it
  where, version

Making mods
  new <Name> [--lua | --content] [--in <folder>]
  check <mod folder>
  pack <mod folder> [out.zip]

Options
  --game <folder>                     the game's folder (Voyage), if it is not found by itself
  --json                              one JSON object as the answer
  --yes                               yes to every question
  --allow-dll                         with --json: install mods with a DLL, which are refused without it

Everything else goes to the running game.
)";

struct Usage : std::runtime_error {
    using std::runtime_error::runtime_error;
};
namespace {
class Cli {
    std::vector<std::wstring> a; // the command's own words
    bool as_json = false, yes = false, lua = false, content = false, to_default = false, dlls = false;
    std::optional<fs::path> given_game, given_in;
    World world;
    Reply r;

    std::string word(size_t i) { return i < a.size() ? util::narrow(a[i]) : ""; }
    void need(size_t least, size_t most, const char* usage) {
        if (a.size() - 1 < least || a.size() - 1 > most) throw Usage(std::string("Usage: keelctl ") + usage);
    }
    Game game() { return Game::find(world.places, given_game); }
    Saves saves() { return world.saves ? Saves{*world.saves} : Saves::of_this_pc(); }
    bool agreed(const std::string& question) { return yes || (!as_json && world.ask && world.ask(question)); }
    // Names and texts come from strangers' mods; control characters in them could drive the terminal.
    static std::string harmless(std::string s) {
        std::erase_if(s, [](char c) { return ((unsigned char)c < 32 && c != '\n' && c != '\t') || c == 127; });
        return s;
    }
    void say(json::Object& j, const std::string& text) { r.out = as_json ? j.done().text + "\n" : harmless(text); }
    json::Object good() { return std::move(json::Object().put("ok", true)); }

    static std::string human(uint64_t n) {
        char b[32];
        if (n < 1024)
            snprintf(b, sizeof b, "%d bytes", (int)n);
        else if (n < 1 << 20)
            snprintf(b, sizeof b, "%.0f KB", n / 1024.0);
        else
            snprintf(b, sizeof b, "%.1f MB", n / 1048576.0);
        return b;
    }
    static std::string mods_text(const std::vector<Mod>& all) {
        std::string s;
        for (auto& m : all) {
            s += m.info.name + (m.info.version.empty() ? "" : " " + m.info.version) + "  [" + m.id + "]  " +
                 (m.state == "unknown"      ? "on"
                     : m.state == "restart" ? "restart the game to finish"
                                            : m.state) +
                 "\n";
            if (!m.problem.empty()) s += "    " + m.problem + "\n";
        }
        return s.empty() ? "No mods are installed. Add one with: keelctl install <archive or folder>\n" : s;
    }
    static std::string checks_text(const std::vector<Check>& all) {
        std::string s;
        for (auto& c : all) {
            s += (c.result == "ok" ? "ok       " : c.result == "warning" ? "WARNING  " : "PROBLEM  ") + c.text + "\n";
            if (!c.fix.empty()) s += "         -> " + c.fix + "\n";
        }
        return s;
    }

    void do_list() {
        need(0, 0, "list");
        auto g = game();
        auto all = list(g);
        Status st(g);
        std::vector<json::Raw> mods;
        for (auto& m : all) {
            std::vector<std::string> needs;
            for (auto& n : m.info.needs) needs.push_back(manifest::str(n));
            mods.push_back(json::Object()
                    .put("id", m.id)
                    .put("name", m.info.name)
                    .put("version", m.info.version)
                    .put("author", m.info.author)
                    .put("about", m.info.about)
                    .put("homepage", m.info.homepage)
                    .put("license", m.info.license)
                    .put("update", m.info.update)
                    .put("game", m.game)
                    .put("enabled", m.enabled)
                    .put("state", m.state)
                    .put("problem", m.problem)
                    .put("code", m.code)
                    .put("script", m.script)
                    .put("content", m.content)
                    .put("paks", m.paks)
                    .put("settings", m.settings)
                    .put("requires", needs)
                    .put("needed_by", m.needed_by)
                    .put("size", m.size)
                    .done());
        }
        const bool runs = g.running() != 0;
        // of the last start if the game does not run: the player wants to know why the mods were off
        auto problem = runs && !st.live ? "" : st["keel.problem"];
        auto j = good();
        j.put("root", text(g.root))
            .put("keel", g.keel())
            .put("running", runs)
            .put("build", st["keel.build"])
            .put("safe_mode", st["keel.safe_mode"] == "true" && (st.live || !runs))
            .put("problem", problem)
            .put("mods", mods);
        std::string s = g.keel().empty() ? "Keel is not installed in the game.\n" : "";
        if (!problem.empty()) s += "Keel stopped at its last start: " + problem + "\n";
        say(j, s + mods_text(all));
    }
    static json::Object installed_json(const Installed& i) {
        json::Object j;
        j.put("ok", true)
            .put("id", i.mod.id)
            .put("name", i.mod.info.name)
            .put("version", i.mod.info.version)
            .put("previous", i.previous)
            .put("code", i.mod.code)
            .put("script", i.mod.script)
            .put("kept_settings", i.kept)
            .put("left_out", i.left_out)
            .put("warnings", i.warnings);
        return j;
    }
    void do_install() {
        need(1, 1, "install <archive or folder>");
        auto many = [&](auto& ids) {
            return agreed(
                "There are " + std::to_string(ids.size()) + " mods in it: " + join(ids) + ". Install all of them?");
        };
        // A person reads the note about a DLL below. A tool has to ask its person first and then say so.
        auto all = install(game(), a[1], many, dlls || !as_json);
        std::string s;
        std::vector<json::Raw> each;
        for (auto& i : all) {
            each.push_back(installed_json(i).done());
            auto name = i.mod.info.name + (i.mod.info.version.empty() ? "" : " " + i.mod.info.version);
            s +=
                name + " is installed" +
                (i.previous.empty() ? "."
                                    : "; it replaces " +
                                          (i.previous == "unknown" ? "a version without a number" : i.previous) + ".") +
                "\n";
            if (!i.kept.empty()) s += "Your changed settings were kept: " + join(i.kept) + ".\n";
            if (!i.left_out.empty()) s += "Left out: " + join(i.left_out) + "\n";
            for (auto& w : i.warnings) s += "Note: " + w + "\n";
        }
        auto j = installed_json(all[0]);
        if (all.size() > 1) j.put("mods", each);
        say(j, s);
    }
    void do_remove() {
        need(1, 1, "remove <mod>");
        auto x = remove(game(), word(1));
        std::vector<std::string> warnings;
        if (!x.mod.needed_by.empty())
            warnings.push_back(join(x.mod.needed_by) + " needs it and will not run without it.");
        auto j = good();
        j.put("id", x.mod.id)
            .put("name", x.mod.info.name)
            .put("version", x.mod.info.version)
            .put("moved_to", text(x.to))
            .put("warnings", warnings);
        std::string s = x.mod.info.name + " is removed. " +
                        (x.to.empty() ? "" : "A copy is kept in " + text(x.to) + ". ") + "Your settings of it stay.\n";
        for (auto& w : warnings) s += "Note: " + w + "\n";
        say(j, s);
    }
    void do_switch(bool on) {
        need(1, 1, on ? "enable <mod>" : "disable <mod>");
        auto g = game();
        auto said = switch_mod(g, word(1), on);
        auto j = good();
        auto all = list(g);
        auto& m = pick(all, word(1));
        j.put("id", m.id).put("enabled", on).put("text", said);
        say(j, said + "\n");
    }
    void do_settings() {
        need(1, 3, "settings <mod> [key [value | --default]]");
        if (to_default && a.size() != 3) throw Usage("Usage: keelctl settings <mod> <key> --default");
        auto g = game();
        auto mods = list(g);
        auto& m = pick(mods, word(1));
        std::vector<Option> all;
        bool changed = to_default || a.size() == 4;
        if (changed) {
            auto v = word(3);
            all = {set_option(g, m, word(2), to_default ? nullptr : &v)};
        } else
            all = options(g, m);
        if (a.size() == 3 && !changed) {
            std::erase_if(all, [&](auto& o) { return !same(o.key, word(2)); });
            if (all.empty()) throw Error(m.info.name + " has no setting " + word(2) + ".");
        }
        std::vector<json::Raw> list;
        std::string s, group;
        for (auto& o : all) {
            list.push_back(json::Object()
                    .put("key", o.key)
                    .put("type", settings::type_name(o.type))
                    .put("value", o.value)
                    .put("default", o.before)
                    .put("name", o.name)
                    .put("about", o.about)
                    .put("group", o.group)
                    .put("min", o.min)
                    .put("max", o.max)
                    .put("step", o.step)
                    .put("choices", o.choices)
                    .put("restart", o.restart)
                    .done());
            if (!changed && o.group != group) s += (s.empty() ? "" : "\n") + o.group + "\n", group = o.group;
            s += o.key + " = " + o.value + (o.value == o.before ? "" : "  (default " + o.before + ")") + "\n";
            if (changed && o.restart && g.running()) s += "It counts after a restart of the game.\n";
            if (changed) continue;
            std::string about = o.about;
            if (!o.choices.empty()) about += (about.empty() ? "" : " ") + ("One of: " + join(o.choices) + ".");
            if (o.min < o.max)
                about +=
                    (about.empty() ? "" : " ") + ("From " + json::value(o.min) + " to " + json::value(o.max) + ".");
            if (!about.empty()) s += "    " + about + "\n";
        }
        auto j = good();
        j.put("id", m.id).put("settings", list);
        say(j, s.empty() ? m.info.name + " has no settings.\n" : s);
    }
    static json::Raw backup_json(const Backup& b) {
        return json::Object()
            .put("name", b.name)
            .put("time", b.time)
            .put("size", b.size)
            .put("files", b.files)
            .put("kind", b.kind)
            .done();
    }
    void do_saves() {
        const auto what = word(1);
        if (what.empty() || what == "backup")
            need(0, 1, "saves [backup | restore <name>]");
        else if (what == "restore")
            need(2, 2, "saves restore <name>");
        else
            throw Usage("Usage: keelctl saves [backup | restore <name>]");
        auto g = game();
        auto j = good();
        if (what == "backup") {
            auto b = back_up(g, saves());
            j.put("backup", backup_json(b));
            return say(j, "The saves are copied: " + b.name + " (" + human(b.size) + ")\n");
        }
        if (what == "restore") {
            if (!agreed("This replaces the saves you have now with the copy " + word(2) +
                        ". The ones you have now are copied first. Go on?"))
                throw Error("Nothing was changed. Add --yes to replace the saves you have now.");
            auto before = restore(g, saves(), word(2));
            j.put("restored", word(2)).put("before", before.name);
            return say(j, "The saves of " + word(2) + " are back." +
                              (before.name.empty() ? "" : " What was there before is kept as " + before.name + ".") +
                              "\n");
        }
        std::vector<json::Raw> list;
        std::string s;
        for (auto& b : backups(g)) {
            list.push_back(backup_json(b));
            s += b.name + "  " + human(b.size) + ", " + std::to_string(b.files) + (b.files == 1 ? " file" : " files") +
                 "\n";
        }
        j.put("backups", list);
        say(j, s.empty() ? "There are no copies yet. Keel makes one at every start of the game.\n" : s);
    }
    void do_profile() {
        const char* usage = "profile [save|use|delete <name> | export <file> | import <file>]";
        const auto what = word(1);
        need(what.empty() ? 0 : 2, what.empty() ? 0 : 2, usage);
        auto g = game();
        std::string s;
        std::vector<std::string> notes;
        auto name = word(2);
        if (what == "save")
            s = "Saved " + name + " with " + std::to_string(save_profile(g, name).mods.size()) + " mods.\n";
        else if (what == "use")
            s = "The mods of " + use_profile(g, name, notes).name + " are on, all others are off.\n";
        else if (what == "delete")
            delete_profile(g, name), s = "The profile " + name + " is deleted. The mods stay as they are.\n";
        else if (what == "export") {
            std::error_code ec;
            if (fs::exists(a[2], ec) && !agreed(name + " exists already. Replace it?"))
                throw Error(name + " exists already. Add --yes to replace it.");
            s = "Written: " + std::to_string(export_profile(g, a[2]).mods.size()) + " mods to " + name + "\n";
        } else if (what == "import") {
            auto p = import_profile(g, a[2], notes);
            s = "Imported as " + p.name + ". To switch to it: keelctl profile use \"" + p.name + "\"\n", name = p.name;
        } else if (!what.empty())
            throw Usage(std::string("Usage: keelctl ") + usage);
        for (auto& n : notes) s += "Note: " + n + "\n";
        auto active = active_profile(g);
        std::vector<json::Raw> list;
        for (auto& p : profiles(g)) {
            list.push_back(json::Object().put("name", p.name).put("mods", p.mods).done());
            if (what.empty())
                s += (p.name == active ? "* " : "  ") + p.name + ": " + (p.mods.empty() ? "no mods" : join(p.mods)) +
                     "\n";
        }
        auto j = good();
        j.put("active", active).put("profiles", list).put("warnings", notes);
        if (what == "import") j.put("name", name);
        say(j, s.empty() ? "No profiles yet. 'keelctl profile save <name>' saves which mods are on now.\n" : s);
    }
    void do_doctor() {
        need(0, 0, "doctor");
        auto all = doctor(game());
        std::vector<json::Raw> list;
        for (auto& c : all) {
            list.push_back(json::Object()
                    .put("name", c.name)
                    .put("result", c.result)
                    .put("text", c.text)
                    .put("fix", c.fix)
                    .done());
            if (c.result == "problem") r.code = 1;
        }
        auto j = good();
        j.put("checks", list);
        say(j, checks_text(all));
    }
    void do_report() {
        need(0, 1, "report [file.zip]");
        auto g = game();
        std::error_code ec;
        if (a.size() > 1 && fs::exists(a[1], ec) && !agreed(word(1) + " exists already. Replace it?"))
            throw Error(word(1) + " exists already. Add --yes to replace it.");
        std::vector<std::string> warnings;
        auto f = report(g, a.size() > 1 ? fs::path(a[1]) : fs::path(), mods_text(list(g)), checks_text(doctor(g)),
            secrets_of_this_pc(), warnings);
        std::string notes;
        for (auto& w : warnings) {
            w += " could not be read, so it is not in the report.";
            notes += "Note: " + w + "\n";
        }
        auto j = good();
        j.put("file", text(f)).put("warnings", warnings);
        say(j, "Written: " + text(f) +
                   "\nYour name, the PC's name and Steam numbers are replaced. Have a look before you post it: mods "
                   "write to the log too.\n" +
                   notes);
    }
    static std::vector<json::Raw> findings_json(const std::vector<Finding>& all) {
        std::vector<json::Raw> r;
        for (auto& f : all)
            r.push_back(json::Object()
                    .put("result", f.level == Finding::Note ? "warning" : "problem")
                    .put("text", f.text)
                    .done());
        return r;
    }
    static std::string findings_text(const std::vector<Finding>& all) {
        std::string s;
        for (auto& f : all) s += (f.level == Finding::Note ? "Note: " : "Problem: ") + f.text + "\n";
        return s;
    }
    void do_check() {
        need(1, 1, "check <mod folder>");
        auto id = id_of_folder(a[1]);
        auto dir = finished(a[1], id);
        auto all = check(dir, id);
        auto c = look(dir, id);
        r.code = has(all, Finding::Mistake);
        json::Object j;
        j.put("ok", !r.code)
            .put("id", id)
            .put("name", c.info.name)
            .put("version", c.info.version)
            .put("code", c.code)
            .put("script", c.script)
            .put("content", c.content)
            .put("paks", c.paks)
            .put("settings", c.settings);
        for (auto& f : all)
            if (r.code && f.level != Finding::Note) {
                j.put("error", f.text);
                break;
            }
        j.put("checks", findings_json(all));
        say(j, findings_text(all) + (r.code ? id + " needs work.\n" : id + " looks fine.\n"));
    }
    void do_pack() {
        need(1, 2, "pack <mod folder> [out.zip]");
        auto p = pack(a[1], a.size() > 2 ? fs::path(a[2]) : fs::path(), yes);
        auto j = good();
        j.put("file", text(p.file))
            .put("id", p.id)
            .put("version", p.version)
            .put("files", p.files)
            .put("left_out", p.left_out)
            .put("checks", findings_json(p.findings));
        std::string s;
        for (auto& f : p.files) s += "  " + f + "\n";
        if (!p.left_out.empty()) s += "Left out: " + join(p.left_out) + "\n";
        say(j, s + findings_text(p.findings) + "Packed: " + text(p.file) + "\n");
    }
    void do_new() {
        need(1, 1, "new <Name> [--lua | --content] [--in <folder>]");
        if (lua && content) throw Usage("Choose one of --lua and --content.");
        auto kind = lua ? Kind::Lua : content ? Kind::Content : Kind::Cpp;
        auto dir =
            make_new(word(1), kind, given_in.value_or(fs::path()), world.places.exe_folder / "sdk" / "templates");
        auto j = good();
        j.put("id", word(1)).put("folder", text(dir));
        std::string next = kind == Kind::Cpp ? "Build it:   cmake -S \"" + text(dir) + "\" -B \"" +
                                                   text(dir / "build") + "\" -A x64\n            cmake --build \"" +
                                                   text(dir / "build") + "\" --config Release\n"
                                             : "";
        auto ready = kind == Kind::Cpp ? dir / "build" / "mods" / dir.filename() : dir;
        say(j, "Made " + text(dir) + "\n" + next + "Try it:     keelctl install \"" + text(ready) +
                   "\"\nShare it:   keelctl pack \"" + text(ready) + "\"\n");
    }
    void do_where() {
        need(0, 0, "where");
        auto g = game();
        std::error_code ec;
        bool installed = fs::exists(g.root / "keel.dll", ec);
        auto j = good();
        j.put("game", text(g.folder)).put("root", text(g.root)).put("installed", installed).put("store", g.store);
        say(j, "Game: " + text(g.folder) + "\nKeel: " + text(g.root) + (installed ? "" : "  (not installed)") + "\n");
    }
    void do_version() {
        need(0, 0, "version");
        std::string keel;
        try {
            keel = game().keel();
        } catch (const Error&) { // knowing its own version does not take a game
        }
        auto j = good();
        j.put("keelctl", KEEL_VERSION).put("keel", keel);
        say(j, "keelctl " KEEL_VERSION "\nKeel " + (keel.empty() ? "is not installed" : keel) + "\n");
    }
    std::optional<std::string> to_game(std::string& why) {
        std::string line;
        for (auto& w : a) {
            auto s = util::narrow(w);
            line += (line.empty() ? "" : " ") + (s.empty() || s.find(' ') != s.npos ? "\"" + s + "\"" : s);
        }
        std::optional<Game> g;
        try {
            g = game();
        } catch (const Error&) {
            if (given_game) throw;
        }
        return ask_game(g ? &*g : nullptr, line, why);
    }
    void do_help() {
        auto j = good();
        std::string s = HELP, why;
        if (a.size() == 1)
            if (auto more = to_game(why)) s += "\nIn the running game:\n" + *more;
        j.put("text", s);
        say(j, s);
    }
    void do_forward() {
        std::string why;
        auto said = to_game(why);
        if (!said)
            throw Error("'" + word(0) + "' is a command for the running game. " + why +
                        " 'keelctl help' lists what works without it.");
        r.code = said->find("FAILED\n") != said->npos || said->starts_with("error") || said->starts_with("failed: ");
        json::Object j;
        j.put("ok", !r.code);
        if (r.code) j.put("error", util::trim(*said));
        j.put("text", *said);
        say(j, *said);
    }

    void read(std::vector<std::wstring> args) {
        for (size_t i = 0; i < args.size(); ++i) {
            auto& s = args[i];
            auto next = [&]() -> fs::path {
                if (i + 1 == args.size() || args[i + 1].empty())
                    throw Usage(util::narrow(s) + " needs a folder behind it.");
                return args[++i];
            };
            const bool making = !a.empty() && a[0] == L"new";
            if (s == L"--") { // what follows is meant literally, such as a value that looks like an option
                a.insert(a.end(), args.begin() + i + 1, args.end());
                break;
            }
            if (s == L"--json")
                as_json = true;
            else if (s == L"--yes" || s == L"-y")
                yes = true;
            else if (s == L"--allow-dll")
                dlls = true;
            else if (s == L"--game")
                given_game = next();
            else if (s == L"--saves")
                world.saves = next();
            else if (s == L"--in" && making)
                given_in = next();
            else if (s == L"--lua" && making)
                lua = true;
            else if (s == L"--content" && making)
                content = true;
            else if (s == L"--default" && !a.empty() && a[0] == L"settings")
                to_default = true;
            else if (s == L"--help" || s == L"-h" || s == L"/?")
                a.insert(a.begin(), L"help");
            else if (s == L"--version" && a.empty())
                a.push_back(L"version");
            else
                a.push_back(s);
        }
        if (a.empty()) a.push_back(L"help");
    }
    void fail(int code, const std::string& what, const std::vector<std::string>& mods = {},
        const std::vector<NeedsConsent::Program>& programs = {}) {
        r.code = code, r.out.clear();
        if (as_json) {
            json::Object j;
            j.put("ok", false).put("error", what);
            if (!mods.empty()) j.put("mods", mods);
            if (!programs.empty()) {
                std::vector<json::Raw> list;
                for (auto& p : programs)
                    list.push_back(json::Object()
                            .put("id", p.id)
                            .put("name", p.name)
                            .put("version", p.version)
                            .put("files", p.files)
                            .done());
                j.put("needs_consent", true).put("programs", list);
            }
            r.out = j.done().text + "\n";
        } else
            r.err = harmless(what) + "\n";
    }

public:
    explicit Cli(World w) : world(std::move(w)) {}
    Reply go(std::vector<std::wstring> args) {
        as_json = std::find(args.begin(), std::find(args.begin(), args.end(), L"--"), L"--json") !=
                  std::find(args.begin(), args.end(), L"--"); // also for what goes wrong while reading them
        try {
            read(std::move(args));
            const std::pair<const char*, void (Cli::*)()> commands[] = {{"list", &Cli::do_list},
                {"install", &Cli::do_install}, {"remove", &Cli::do_remove}, {"settings", &Cli::do_settings},
                {"saves", &Cli::do_saves}, {"profile", &Cli::do_profile}, {"doctor", &Cli::do_doctor},
                {"report", &Cli::do_report}, {"check", &Cli::do_check}, {"pack", &Cli::do_pack}, {"new", &Cli::do_new},
                {"where", &Cli::do_where}, {"version", &Cli::do_version}, {"help", &Cli::do_help}};
            const auto c = word(0);
            if (c == "enable" || c == "disable")
                do_switch(c == "enable");
            else if (auto i =
                         std::find_if(std::begin(commands), std::end(commands), [&](auto& x) { return c == x.first; });
                i != std::end(commands))
                (this->*i->second)();
            else
                do_forward();
        } catch (const Usage& e) { fail(2, e.what()); } catch (const NeedsConsent& e) {
            fail(1, e.what(), {}, e.programs);
        } catch (const Error& e) {
            fail(1, e.what(), e.mods);
        } catch (const std::exception& e) { // out of memory, a drive that went away
            fail(1, std::string("Something unexpected went wrong: ") + e.what());
        }
        return std::move(r);
    }
};
} // namespace
Reply command_line(std::vector<std::wstring> args, World w) { return Cli(std::move(w)).go(std::move(args)); }
} // namespace manager
