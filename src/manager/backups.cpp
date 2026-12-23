#include "backups.h"
#include "saves.h"
#include "util.h"
#include <windows.h>
#include <algorithm>
#include <map>

namespace manager {
static const char HAND[] = "_by-hand";
Saves Saves::of_this_pc() {
    auto p = fs::path(saves::folder(L"Saved")); // ...\Voyage\Saved\SaveGames
    if (p.empty()) throw Error("Windows does not say where the saves are.");
    return {p.parent_path().parent_path()};
}
static Backup describe(const fs::path& dir, const std::wstring& profile) {
    Backup b;
    auto n = text(dir.filename());
    b.folder = dir, b.profile = profile;
    b.name = profile == L"Saved" ? n : util::narrow(profile) + "/" + n;
    b.kind = n.ends_with(HAND) ? "by-hand" : n.ends_with("_before-mods-changed") ? "before-mods-changed" : "auto";
    if (n.size() >= 19) {
        b.time = n.substr(0, 19);
        b.time[10] = 'T', b.time[13] = b.time[16] = ':';
    }
    for (auto& e : tree(dir))
        if (!e.dir) b.size += e.size, ++b.files;
    return b;
}
static bool stamped(const std::string& n) { // 2026-12-23_18-05-59
    return n.size() >= 19 && std::equal(n.begin(), n.begin() + 19, "0000-00-00_00-00-00", [](char c, char p) {
        return p == '0' ? c >= '0' && c <= '9' : c == p;
    }) && !n.ends_with(".part");
}
std::vector<Backup> backups(const Game& g) {
    std::vector<Backup> r;
    for (auto& p : children(g.root / "state" / "saves", true))
        for (auto& d : children(p, true))
            if (stamped(text(d.filename()))) r.push_back(describe(d, p.filename().wstring()));
    std::stable_sort(r.begin(), r.end(), [](auto& a, auto& b) { return a.time > b.time; });
    return r;
}
static std::map<std::wstring, uint64_t> contents(const fs::path& dir) {
    std::map<std::wstring, uint64_t> r;
    for (auto& e : tree(dir))
        if (!e.dir) r[e.rel.wstring()] = e.size;
    return r;
}
static void copy_checked(const fs::path& from, const fs::path& to) { // appears under its name only when it is complete
    auto part = to;
    part += L".part";
    remove_tree(part);
    try {
        copy_tree(from, part);
        if (contents(from) != contents(part)) throw Error("The copy of the saves is not complete. Is the disk full?");
        if (!move_folder(part, to)) throw Error(text(to) + " could not be made.");
    } catch (...) {
        remove_tree(part);
        throw;
    }
}
Backup back_up(const Game& g, const Saves& s, const std::wstring& profile) {
    auto from = s.home / profile / "SaveGames";
    std::error_code ec;
    if (!fs::is_directory(from, ec) || contents(from).empty()) throw Error("There are no saves in " + text(from) + ".");
    auto home = g.root / "state" / "saves" / profile;
    make_folder(home);
    auto to = home / (saves::stamp() + HAND);
    for (; fs::exists(to, ec); to = home / (saves::stamp() + HAND)) Sleep(200); // two within one second
    copy_checked(from, to);
    return describe(to, profile);
}
Backup restore(const Game& g, const Saves& s, const std::string& given) {
    auto name = given;
    std::replace(name.begin(), name.end(), '\\', '/');
    auto all = backups(g);
    auto b = std::find_if(all.begin(), all.end(), [&](auto& x) { return same(x.name, name); });
    if (b == all.end()) throw Error("There is no backup called " + given + ". 'keelctl saves' lists them.");
    if (!b->files) throw Error("The backup " + b->name + " is empty, so it was not restored.");
    std::error_code ec;
    // every copy of the game uses the same saves
    const bool usual = fs::equivalent(s.home, Saves::of_this_pc().home, ec);
    auto closed = [&] {
        if (usual ? g.any_copy_running() : g.running() != 0)
            throw Error("Close the game first. It would overwrite the restored saves.");
    };
    closed();
    Lock lock(g.root);
    auto to = s.home / b->profile / "SaveGames", fresh = s.home / b->profile / "SaveGames.keel-new",
         old = s.home / b->profile / "SaveGames.keel-old";
    if (is_link(to))
        throw Error(text(to) +
                    " is a link to another folder, so it was left alone. To go back to this backup, copy "
                    "the files of " +
                    text(b->folder) + " there by hand.");
    if (fs::exists(old, ec) && !fs::exists(to, ec) && !move_folder(old, to)) // an earlier restore was cut off
        throw Error("Your saves are in " + text(old) + " since an earlier restore, and could not be moved back to " +
                    text(to) + ". Do that by hand first.");
    Backup before;
    const bool there = fs::exists(to, ec);
    if (there && !contents(to).empty()) before = back_up(g, s, b->profile);
    make_folder(to.parent_path());
    remove_tree(fresh);
    copy_checked(b->folder, fresh);
    try {
        closed(); // the copying took a while
    } catch (...) {
        remove_tree(fresh);
        throw;
    }
    if (there) {
        auto aside = old; // left by an earlier restore that failed; there may be no other copy of it
        aside += "-" + saves::stamp();
        if (fs::exists(old, ec) && !contents(old).empty()) move_folder(old, aside);
        if (fs::exists(old, ec) && contents(old).empty()) remove_tree(old);
        if (!move_folder(to, old)) {
            remove_tree(fresh);
            throw Error("The saves are in use by another program. Nothing was changed.");
        }
    }
    if (!move_folder(fresh, to)) {
        const bool back = !there || move_folder(old, to);
        remove_tree(fresh);
        if (!back)
            throw Error("The backup could not be put into " + text(to) +
                        ", and the saves you had could not be moved back. They are in " + text(old) +
                        (before.name.empty() ? "." : ", and a copy of them is the backup " + before.name + "."));
        throw Error("The saves could not be put back into " + text(to) + ". Nothing was changed.");
    }
    remove_tree(old);
    return before;
}
} // namespace manager
