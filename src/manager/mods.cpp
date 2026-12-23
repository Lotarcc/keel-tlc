#include "mods.h"
#include "util.h"
#include <windows.h>
#include <algorithm>

namespace manager {
std::string join(const std::vector<std::string>& v, std::string_view between) {
    std::string r;
    for (auto& s : v) (r += r.empty() ? "" : between) += s;
    return r;
}
static const std::string* reason(const Reasons& off, const std::string& id) {
    for (auto& [k, v] : off)
        if (same(k, id)) return &v;
    return nullptr;
}
static void forget(Reasons& off, const std::string& id) {
    std::erase_if(off, [&](auto& x) { return same(x.first, id); });
}
std::vector<Mod> list(const Game& g) {
    std::vector<Mod> r;
    const Status status(g);
    const auto off = read_disabled(g);
    for (auto& d : children(g.root / "mods", true)) {
        auto id = text(d.filename());
        if (!usable_id(id)) continue;
        Mod m;
        static_cast<Contents&>(m) = look(d, id);
        std::error_code ec;
        if (!m.anything() && !fs::exists(d / "mod.ini", ec)) continue;
        m.folder = d, m.size = size_of(d);
        auto why = reason(off, id);
        m.enabled = !why;
        if (why && *why != "by you") m.problem = *why;
        r.push_back(std::move(m));
    }
    std::vector<manifest::Candidate> all;
    for (auto& m : r) all.push_back({&m.info, m.enabled});
    auto plan = manifest::resolve(all, g.keel_version());
    for (size_t i = 0; i < r.size(); ++i) {
        auto& m = r[i];
        if (m.enabled && !m.anything()) m.problem = "has nothing to run";
        if (m.enabled && !plan.blocked[i].empty()) m.problem = plan.blocked[i];
        m.state = !m.enabled ? "off" : m.problem.empty() ? "unknown" : "stopped";
        if (status.live) {
            if (auto s = status["mod." + m.id + ".state"]; !s.empty()) {
                m.state = s;
                if (auto p = status["mod." + m.id + ".problem"]; !p.empty()) m.problem = p;
            } else if (status["keel.phase"] == "stopped" && m.enabled)
                m.state = "stopped";
        }
        for (auto& n : m.info.needs)
            for (auto& x : r)
                if (same(x.id, n.id)) x.needed_by.push_back(m.id);
    }
    // in the order they load, then those that cannot
    std::vector<Mod> sorted;
    std::vector<bool> done(r.size());
    for (size_t i : plan.order) done[i] = true, sorted.push_back(std::move(r[i]));
    for (size_t i = 0; i < r.size(); ++i)
        if (!done[i]) sorted.push_back(std::move(r[i]));
    return sorted;
}
Mod& pick(std::vector<Mod>& all, const std::string& name) {
    for (auto& m : all)
        if (same(m.id, name)) return m;
    for (auto& m : all)
        if (same(m.info.name, name)) return m;
    std::vector<std::string> ids;
    for (auto& m : all) ids.push_back(m.id);
    throw Error("There is no mod called " + name + ". " +
                (ids.empty() ? "No mods are installed." : "Installed: " + join(ids) + "."));
}

static std::vector<std::string> switch_on(
    std::vector<Mod>& all, const Mod& m, Reasons& off) { // with what it needs, as the game's menu does
    std::vector<std::string> along;
    std::vector<const Mod*> todo{&m};
    while (!todo.empty()) {
        auto x = todo.back();
        todo.pop_back();
        if (x != &m) {
            auto why = reason(off, x->id);
            if (!why || *why != "by you") continue;
            along.push_back(x->id);
        }
        forget(off, x->id);
        for (auto& n : x->info.needs)
            for (auto& y : all)
                if (same(y.id, n.id)) todo.push_back(&y);
    }
    return along;
}
std::string switch_mod(const Game& g, const std::string& name, bool on) {
    auto all = list(g);
    auto m = pick(all, name); // a copy, the list is read again below
    if (g.running()) {
        std::string why;
        // quoted, because an id may have spaces
        if (auto said = ask_game(&g, (on ? "enable \"" : "disable \"") + m.id + "\"", why)) {
            auto s = std::string(util::trim(*said));
            if (s.starts_with(m.id + "  ")) {
                auto state = s.substr(m.id.size() + 2);
                if (state.starts_with("stopped")) throw Error(m.id + " is on but could not start: " + state);
                return m.id + " is " + state + ".";
            }
            if (s.starts_with("failed: ")) s = s.substr(8);
            throw Error(m.id + ": " + s);
        }
    }
    Lock lock(g.root);
    auto off = read_disabled(g);
    std::string r = m.id + (on ? " is on" : " is off");
    if (on) {
        if (auto along = switch_on(all, m, off); !along.empty()) r += ", and " + join(along) + " with it";
    } else
        forget(off, m.id), off[m.id] = "by you";
    write_disabled(g, off);
    r += g.running() ? ". Restart the game." : ".";
    all = list(g);
    if (on) {
        if (auto& now = pick(all, m.id); !now.problem.empty()) r += " It will not run: it " + now.problem + ".";
    } else
        for (auto& x : all)
            if (x.enabled &&
                std::any_of(x.info.needs.begin(), x.info.needs.end(), [&](auto& n) { return same(n.id, m.id); }))
                r += " " + x.info.name + " needs it and will not run either.";
    return r;
}
std::vector<std::string> switch_to(
    const Game& g, const std::vector<std::string>& ids, std::vector<std::string>& notes) {
    auto all = list(g);
    std::vector<std::string> missing;
    auto in = [](const std::vector<std::string>& v, const std::string& id) {
        return std::any_of(v.begin(), v.end(), [&](auto& x) { return same(x, id); });
    };
    for (auto& id : ids)
        if (std::none_of(all.begin(), all.end(), [&](auto& m) { return same(m.id, id); })) missing.push_back(id);
    if (g.running()) {
        // off first, last to first, so that nothing is started that has to stop again
        std::vector<std::pair<std::string, bool>> todo;
        for (size_t i = all.size(); i-- > 0;)
            if (all[i].enabled && !in(ids, all[i].id)) todo.push_back({all[i].id, false});
        for (auto& m : all)
            if (!m.enabled && in(ids, m.id)) todo.push_back({m.id, true});
        for (auto& [id, on] : todo) try {
                switch_mod(g, id, on);
            } catch (const Error& e) { notes.push_back(e.what()); }
        return missing;
    }
    Lock lock(g.root);
    auto off = read_disabled(g);
    for (auto& m : all)
        if (in(ids, m.id))
            forget(off, m.id);
        else if (m.enabled)
            off[m.id] = "by you";
    write_disabled(g, off);
    for (auto& m : list(g))
        if (m.enabled && !m.problem.empty()) notes.push_back(m.info.name + " will not run: it " + m.problem + ".");
    return missing;
}

void unlink_paks(const Game& g, const std::string& id) {
    auto dir = g.folder / "Voyage" / "Content" / "Paks" / "~keel";
    if (auto l = dir / util::widen(id); is_link(l)) RemoveDirectoryW(l.c_str()); // the link, never what it points to
    RemoveDirectoryW(dir.c_str());                                               // only succeeds when empty
}
static fs::path trash(const Game& g, const Mod& m) {
    std::string v = m.info.version;
    if (!manifest::parse_version(v) || bad_name(util::widen(v))) v = "unknown";
    return g.root / "state" / "trash" / util::widen(m.id + "-" + v);
}
static bool trash_of(const fs::path& p, const std::string& id) { // <id>-<version>; "A-B-1.0" is not one of A
    auto n = text(p.filename());
    if (n.size() <= id.size() + 1 || !same(n.substr(0, id.size()), id) || n[id.size()] != '-') return false;
    auto v = n.substr(id.size() + 1);
    return v == "unknown" || manifest::parse_version(v);
}
Removed remove(const Game& g, const std::string& name) {
    auto all = list(g);
    Removed r{pick(all, name), {}, {}};
    auto& m = r.mod;
    if (m.paks && g.running()) throw Error("Close the game first: it is using the .pak files of " + m.info.name + ".");
    Lock lock(g.root);
    if (is_link(m.folder)) { // somebody works on this mod elsewhere; only the link is ours
        if (!RemoveDirectoryW(m.folder.c_str())) throw Error("The link " + text(m.folder) + " could not be removed.");
    } else {
        r.kept = rescue_settings(g, m);
        r.to = trash(g, m);
        make_folder(r.to.parent_path());
        remove_tree(r.to);
        if (!move_folder(m.folder, r.to))
            throw Error(m.info.name +
                        " could not be removed: one of its files is in use, or the game folder is write-protected. "
                        "Close the game and other programs that show the folder, then try again.");
        for (auto& old : children(r.to.parent_path(), true))
            if (old != r.to && trash_of(old, m.id)) remove_tree(old);
    }
    unlink_paks(g, m.id);
    DeleteFileW((g.root / "state" / "shipped" / (util::widen(m.id) + L".ini")).c_str());
    if (auto off = read_disabled(g); reason(off, m.id) && !g.running())
        forget(off, m.id), write_disabled(g, off); // the running game would write it back
    return r;
}

fs::path player_config(const Game& g, const std::string& id) { return g.root / "config" / (util::widen(id) + L".ini"); }
std::vector<Option> options(const Game& g, const Mod& m) {
    std::vector<std::string> bad;
    auto shipped = util::parse_ini(util::read_file(m.folder / "config.ini")),
         mine = util::parse_ini(util::read_file(player_config(g, m.id)));
    auto all = settings::parse(util::read_file(m.folder / "settings.ini"), bad);
    if (all.empty()) // an older mod: its config.ini is all there is to know
        for (auto& [k, v] : shipped) {
            settings::Setting s;
            s.key = s.name = k, s.value = v;
            if (k != "mod.priority") all.push_back(s);
        }
    std::vector<Option> r;
    for (auto& s : all) {
        Option o{s};
        auto over = [&](const settings::Values& from) {
            auto i = from.find(s.key);
            if (i == from.end()) return;
            auto v = i->second;
            o.value = settings::check(s, v) ? v : i->second;
        };
        over(shipped), o.before = o.value, over(mine);
        r.push_back(std::move(o));
    }
    return r;
}
Option set_option(const Game& g, const Mod& m, const std::string& key, const std::string* value) {
    auto all = options(g, m);
    auto i = std::find_if(all.begin(), all.end(), [&](auto& o) { return same(o.key, key); });
    if (i == all.end()) {
        std::vector<std::string> keys;
        for (auto& o : all) keys.push_back(o.key);
        throw Error(m.info.name + " has no setting " + key + ". " +
                    (keys.empty() ? "It has no settings at all." : "It has: " + join(keys) + "."));
    }
    auto mine = util::parse_ini(util::read_file(player_config(g, m.id)));
    if (value) {
        auto v = *value;
        if (!settings::check(*i, v)) {
            std::string want = i->type == settings::Type::Choice   ? "one of " + join(i->choices)
                               : i->type == settings::Type::Toggle ? "true or false"
                               : i->type == settings::Type::Number ? "a number"
                               : i->type == settings::Type::Color  ? "a colour like #ff8800"
                               : i->type == settings::Type::Key    ? "a key like E, SpaceBar or LeftMouseButton"
                                                                   : "one line of text";
            throw Error("'" + *value + "' does not work for " + i->key + ". It needs " + want + ".");
        }
        i->value = v;
        if (v == i->before) // so that a better default in an update reaches this player
            mine.erase(i->key);
        else
            mine[i->key] = v;
    } else
        mine.erase(i->key), i->value = i->before;
    make_folder(g.root / "config");
    if (!util::write_file(player_config(g, m.id), settings::write(mine)))
        throw Error(
            "The setting could not be saved in " + text(g.root / "config") + ". Is the game folder write-protected?");
    return *i;
}

static fs::path shipped_file(const Game& g, const std::string& id) {
    return g.root / "state" / "shipped" / (util::widen(id) + L".ini");
}
void remember_shipped(const Game& g, const std::string& id, const fs::path& dir) {
    make_folder(g.root / "state" / "shipped");
    util::write_file(shipped_file(g, id), util::read_file(dir / "config.ini"));
}
std::vector<std::string> rescue_settings(const Game& g, const Mod& old, const fs::path& update) {
    auto now = util::parse_ini(util::read_file(old.folder / "config.ini"));
    if (now.empty()) return {};
    std::error_code ec;
    settings::Values changed;
    if (fs::exists(shipped_file(g, old.id), ec)) {
        auto was = util::parse_ini(util::read_file(shipped_file(g, old.id)));
        for (auto& [k, v] : now)
            if (auto i = was.find(k); i == was.end() || i->second != v) changed[k] = v;
    } else { // unpacked by hand, so nobody knows how it looked. An edited file is newer than everything that came with it.
        fs::file_time_type mine{}, rest{};
        for (auto& e : tree(old.folder)) {
            if (e.dir) continue;
            auto t = fs::last_write_time(e.path, ec);
            (same(e.rel.wstring(), L"config.ini") ? mine : rest) =
                (std::max)(same(e.rel.wstring(), L"config.ini") ? mine : rest, t);
        }
        if (mine <= rest + std::chrono::seconds(2)) return {};
        auto next = update.empty() ? settings::Values{} : util::parse_ini(util::read_file(update / "config.ini"));
        std::vector<std::string> bad;
        auto known = settings::parse(util::read_file(old.folder / "settings.ini"), bad);
        for (auto& [k, v] : now) {
            auto n = next.find(k);
            auto s = std::find_if(known.begin(), known.end(), [&](auto& x) { return x.key == k; });
            if ((n == next.end() || n->second != v) && (s == known.end() || s->value != v)) changed[k] = v;
        }
    }
    auto mine = util::parse_ini(util::read_file(player_config(g, old.id)));
    std::vector<std::string> kept;
    for (auto& [k, v] : changed)
        if (mine.emplace(k, v).second) kept.push_back(k); // what is there already was chosen later
    if (kept.empty()) return {};
    make_folder(g.root / "config");
    if (!util::write_file(player_config(g, old.id), settings::write(mine)))
        throw Error("Your changed settings of " + old.info.name + " could not be saved, so nothing was changed.");
    return kept;
}
} // namespace manager
