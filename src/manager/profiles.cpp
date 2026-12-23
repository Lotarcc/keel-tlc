#include "profiles.h"
#include "util.h"
#include <windows.h>
#include <algorithm>

namespace manager {
static fs::path file_of(const Game& g, const std::string& name) {
    if (name.size() > 60 || name.find_first_of("=;#[]") != name.npos || bad_name(util::widen(name)))
        throw Error(
            "'" + name +
            "' does not work as the name of a profile. Use up to 60 characters that are allowed in a file name.");
    return g.root / "profiles" / (util::widen(name) + L".ini");
}
static std::vector<std::string> split(std::string_view s) {
    std::vector<std::string> r;
    while (!s.empty()) {
        size_t e = s.find(',');
        if (auto w = util::trim(s.substr(0, e)); !w.empty()) r.emplace_back(w);
        s = e == s.npos ? std::string_view{} : s.substr(e + 1);
    }
    return r;
}
static std::vector<std::string> on_now(const Game& g) {
    std::vector<std::string> r;
    for (auto& m : list(g))
        if (m.enabled) r.push_back(m.id);
    std::sort(r.begin(), r.end(), [](auto& a, auto& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
    return r;
}
static void write(const Game& g, const Profile& p) {
    auto f = file_of(g, p.name);
    make_folder(f.parent_path());
    if (!util::write_file(f, "[profile]\nmods = " + join(p.mods) + "\n"))
        throw Error("The profile could not be saved in " + text(f.parent_path()) + ".");
}
std::vector<Profile> profiles(const Game& g) {
    std::vector<Profile> r;
    for (auto& f : children(g.root / "profiles", false))
        if (same(f.extension().wstring(), L".ini"))
            r.push_back({text(f.stem()), split(util::parse_ini(util::read_file(f))["profile.mods"])});
    return r;
}
static Profile pick(const Game& g, const std::string& name) {
    auto all = profiles(g);
    std::vector<std::string> names;
    for (auto& p : all) {
        if (same(p.name, name)) return p;
        names.push_back(p.name);
    }
    throw Error("There is no profile called " + name + ". " +
                (names.empty() ? "None were saved yet." : "Saved: " + join(names) + "."));
}
static fs::path last_file(const Game& g) {
    return g.root / "state" / "profile.txt";
} // of two equal profiles, the one used last is the active one
std::string active_profile(const Game& g) {
    auto on = on_now(g);
    auto installed = list(g);
    auto last = util::read_file(last_file(g));
    std::string r;
    for (auto& p : profiles(g)) {
        // a mod that is gone does not make the profile another one
        std::erase_if(p.mods, [&](auto& id) {
            return std::none_of(installed.begin(), installed.end(), [&](auto& m) { return same(m.id, id); });
        });
        std::sort(p.mods.begin(), p.mods.end(), [](auto& a, auto& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
        if (!std::equal(
                on.begin(), on.end(), p.mods.begin(), p.mods.end(), [](auto& a, auto& b) { return same(a, b); }))
            continue;
        if (r.empty() || p.name == last) r = p.name;
    }
    return r;
}
Profile save_profile(const Game& g, const std::string& name) {
    Profile p{name, on_now(g)};
    write(g, p);
    util::write_file(last_file(g), p.name);
    return p;
}
Profile use_profile(const Game& g, const std::string& name, std::vector<std::string>& notes) {
    auto p = pick(g, name);
    auto missing = switch_to(g, p.mods, notes);
    if (!missing.empty()) notes.push_back("Not installed: " + join(missing) + ".");
    make_folder(g.root / "state");
    util::write_file(last_file(g), p.name);
    return p;
}
void delete_profile(const Game& g, const std::string& name) {
    auto f = file_of(g, pick(g, name).name);
    if (!DeleteFileW(f.c_str())) throw Error(text(f) + " could not be deleted.");
}
Profile export_profile(const Game& g, const fs::path& to) {
    auto name = active_profile(g);
    Profile p{name.empty() ? text(to.stem()) : name, on_now(g)};
    std::string s = "# A list of mods for Keel, the mod loader for The Last Caretaker.\n# To use it: keelctl profile "
                    "import <this file>, then keelctl profile use \"" +
                    p.name + "\"\n[profile]\nname = " + p.name + "\nmods = " + join(p.mods) + "\n";
    for (auto& m : list(g)) {
        if (!m.enabled) continue;
        s += "\n[mod." + m.id + "]\nname = " + m.info.name + "\nversion = " + m.info.version + "\n";
        if (!m.info.homepage.empty()) s += "homepage = " + m.info.homepage + "\n";
        if (!m.info.update.empty()) s += "update = " + m.info.update + "\n";
    }
    std::error_code ec;
    auto f = fs::absolute(to, ec);
    make_folder(f.parent_path());
    if (!util::write_file(f, s)) throw Error(text(f) + " could not be written.");
    return p;
}
Profile import_profile(const Game& g, const fs::path& from, std::vector<std::string>& notes) {
    std::error_code ec;
    if (!fs::is_regular_file(from, ec)) throw Error("There is no file " + text(from) + ".");
    if (fs::file_size(from, ec) > (1u << 20)) throw Error(text(from.filename()) + " is not a list of mods.");
    auto i = util::parse_ini(util::read_file(from));
    if (!i.count("profile.mods"))
        throw Error(text(from.filename()) + " is not a list of mods: it has no [profile] with mods in it.");
    Profile p{i["profile.name"].empty() ? text(from.stem()) : i["profile.name"], split(i["profile.mods"])};
    for (auto& id : p.mods)
        if (!usable_id(id)) throw Error(text(from.filename()) + " names a mod that cannot exist: " + id);
    if (fs::exists(file_of(g, p.name), ec)) { // never replace the player's own
        auto name = p.name;
        for (int n = 2; fs::exists(file_of(g, p.name), ec); ++n) p.name = name + " " + std::to_string(n);
        notes.push_back("There is a profile called " + name + " already, so this one is called " + p.name + ".");
    }
    write(g, p);
    auto all = list(g);
    for (auto& id : p.mods) {
        auto m = std::find_if(all.begin(), all.end(), [&](auto& x) { return same(x.id, id); });
        auto want = i["mod." + id + ".version"], where = i["mod." + id + ".homepage"];
        if (m == all.end())
            notes.push_back(id + (want.empty() ? "" : " " + want) + " is not installed." +
                            (where.empty() ? "" : " Its page: " + where));
        else if (!want.empty() && m->info.version != want)
            notes.push_back(id + ": the list was made with " + want + ", you have " +
                            (m->info.version.empty() ? "an unknown version" : m->info.version) + ".");
    }
    return p;
}
} // namespace manager
