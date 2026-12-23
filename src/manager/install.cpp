#include "install.h"
#include "util.h"
#include <windows.h>
#include <algorithm>

namespace manager {
// ---------------------------------------------------------------- archives
static bool known_archive(
    const fs::path& p) { // tar.exe opens far more, among it lists that pull in other files of this PC
    char b[512]{};
    FILE* f = nullptr;
    if (_wfopen_s(&f, p.c_str(), L"rb") || !f) throw Error(text(p) + " cannot be read.");
    size_t n = fread(b, 1, sizeof b, f);
    fclose(f);
    std::string_view s(b, n);
    return s.starts_with(std::string_view("PK\x03\x04", 4)) ||
           s.starts_with(std::string_view("7z\xBC\xAF\x27\x1C", 6)) ||
           s.starts_with(std::string_view("Rar!\x1A\x07", 6)) || (n > 262 && s.substr(257, 5) == "ustar");
}
static std::string unescape(std::string_view s) { // tar prints \\, \n and \ooo for what would garble a list
    std::string r;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 == s.size()) {
            r += s[i];
            continue;
        }
        auto octal = [&](size_t k) { return k < s.size() && s[k] >= '0' && s[k] <= '7'; };
        if (octal(i + 1) && octal(i + 2) && octal(i + 3)) {
            r += (char)((s[i + 1] - '0') * 64 + (s[i + 2] - '0') * 8 + (s[i + 3] - '0'));
            i += 3;
        } else {
            char c = s[++i];
            r += c == '\\' ? '\\' : '\1'; // a control character: refused later, whichever it is
        }
    }
    return r;
}
static std::vector<std::string_view> lines(std::string_view s) {
    std::vector<std::string_view> r;
    while (!s.empty()) {
        size_t e = s.find('\n');
        auto l = s.substr(0, e);
        if (l.ends_with('\r')) l.remove_suffix(1);
        r.push_back(l);
        s = e == s.npos ? std::string_view{} : s.substr(e + 1);
    }
    return r;
}
static void explain(const Answer& a, bool too_big, Limits limit) {
    if (too_big)
        throw Error("The archive unpacks to more than " + std::to_string(limit.bytes >> 20) + " MB or " +
                    std::to_string(limit.files) + " files. That is not a mod for this game.");
    if (a.stopped) throw Error("The archive took too long to unpack.");
    if (!a.code) return;
    auto has = [&](const char* s) { return a.err.find(s) != a.err.npos; };
    if (has("unreadable filename"))
        throw Error("A file name in the archive has letters that Windows' own unpacker cannot read. Unpack it by hand, "
                    "then install the folder.");
    if (has("assphrase") || has("ncrypt") || has("assword"))
        throw Error("The archive has a password. Unpack it by hand, then install the folder.");
    auto why = std::string(util::trim(a.err.substr(0, a.err.find('\n'))));
    throw Error("The archive cannot be read; it may be damaged. Download it again, or unpack it by hand and install "
                "the folder." +
                (why.empty() ? "" : " (" + why + ")"));
}
void unpack(const fs::path& archive, const fs::path& to, Limits limit) {
    std::error_code ec;
    if (!fs::exists(tar(), ec))
        throw Error("Windows' own tar.exe is missing. Unpack the archive by hand and install the folder.");
    if (!known_archive(archive)) throw Error(text(archive.filename()) + " is not a zip, 7z, rar or tar archive.");
    if (fs::file_size(archive, ec) > limit.bytes)
        throw Error("The archive is larger than " + std::to_string(limit.bytes >> 20) +
                    " MB. That is not a mod for this game.");
    make_folder(to);
    // Under a plain name in a folder of our own: tar.exe never sees a path it could stumble over, and nobody swaps the file.
    Scratch work(to.parent_path());
    auto own = work.dir / "archive";
    if (!CreateHardLinkW(own.c_str(), archive.c_str(), nullptr) && !CopyFileW(archive.c_str(), own.c_str(), TRUE))
        throw Error(text(archive) + " could not be copied. Is the disk full?");

    auto full = run(tar(), {L"-tvf", L"archive"}, work.dir), names = run(tar(), {L"-tf", L"archive"}, work.dir);
    explain(full, false, limit), explain(names, false, limit);
    auto a = lines(full.out), b = lines(names.out);
    if (a.size() != b.size()) throw Error("The archive has a confusing list of files. It was not unpacked.");
    if (b.size() > limit.files) explain(full, true, limit);
    uint64_t sum = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        auto name = unescape(b[i]),
             shown = std::string(b[i].substr(0, 200)); // as tar prints it, without control characters
        if (a[i].empty() || (a[i][0] != '-' && a[i][0] != 'd'))
            throw Error("The archive has a link or another special file in it (" + shown +
                        "). Mods may only have ordinary files. Nothing was unpacked.");
        if (auto why = bad_path(name); !why.empty())
            throw Error("The archive has " + why + " in it (" + shown + "). Nothing was unpacked.");
        std::string_view l = a[i];
        for (int column = 0; column < 4; ++column) { // access, links, owner, group, then the size
            l = l.substr((std::min)(l.find(' '), l.size()));
            l = l.substr((std::min)(l.find_first_not_of(' '), l.size()));
        }
        sum += _strtoui64(std::string(l.substr(0, l.find(' '))).c_str(), nullptr, 10);
        if (sum > limit.bytes) explain(full, true, limit);
    }

    // The list may lie, so what really arrives counts.
    bool too_big = false;
    auto grew = [&] {
        uint64_t n = 0;
        try {
            for (auto& e : tree(to, limit.files))
                if ((n += e.size) > limit.bytes) return true;
        } catch (const Error&) { return true; }
        return false;
    };
    auto folder = L"../" + to.filename().wstring();
    auto done = run(tar(), {L"-xf", L"archive", L"-C", folder, L"--no-same-owner", L"--no-same-permissions"}, work.dir,
        [&] { return !(too_big = grew()); });
    explain(done, too_big || grew(), limit);
    for (auto& e : tree(to)) {
        if (e.link) throw Error("The archive has a link in it (" + text(e.rel) + "). It was not installed.");
        if (bad_name(e.path.filename().wstring()))
            throw Error(
                "The archive has a file name Windows does not allow (" + text(e.rel) + "). It was not installed.");
    }
}

// ---------------------------------------------------------------- finding the mod
static std::string keel_dll(const fs::path& dir) { // the name of the only DLL that is a Keel mod
    std::string r;
    for (auto& f : children(dir, false))
        if (same(f.extension().wstring(), L".dll") && read_dll(f).keel_mod()) {
            if (!r.empty()) return "";
            r = text(f.stem());
        }
    return r;
}
static bool is_mod(const fs::path& dir) {
    std::error_code ec;
    if (same(dir.filename().wstring(), L"keel") && fs::exists(dir / "keel.dll", ec)) return false; // Keel itself
    if (fs::is_regular_file(dir / "mod.ini", ec)) return true;
    if (fs::is_regular_file(dir / "main.lua", ec))
        return !same(dir.filename().wstring(), L"Scripts"); // that is how UE4SS has it
    if (fs::is_regular_file(dir / (dir.filename().wstring() + L".dll"), ec) || !keel_dll(dir).empty()) return true;
    auto any = [&](const char* sub, const wchar_t* ending) {
        auto all = children(dir / sub, false);
        return std::any_of(all.begin(), all.end(), [&](auto& f) { return same(f.extension().wstring(), ending); });
    };
    return any("content", L".ini") || any("paks", L".pak");
}
static std::string id_of(const fs::path& dir, const std::string& name) {
    std::error_code ec;
    if (auto i = util::parse_ini(util::read_file(dir / "mod.ini")); !i["mod.id"].empty()) return i["mod.id"];
    if (fs::is_regular_file(dir / (util::widen(name) + L".dll"), ec)) return name;
    if (auto d = keel_dll(dir); !d.empty()) return d;
    return name;
}
std::vector<Found> find_mods(const fs::path& top, const std::string& name) {
    std::vector<Found> r;
    // laid out from the game folder, or from somewhere on the way to keel\mods
    std::vector<std::pair<fs::path, int>> todo{{top, 0}};
    while (!todo.empty()) {
        auto [dir, depth] = std::move(todo.back());
        todo.pop_back();
        if (same(dir.filename().wstring(), L"mods") && same(dir.parent_path().filename().wstring(), L"keel")) {
            for (auto& d : children(dir, true)) r.push_back({d, text(d.filename())});
            continue;
        }
        if (depth < 6 && !is_link(dir))
            for (auto& d : children(dir, true)) todo.push_back({d, depth + 1});
    }
    if (!r.empty()) return r;
    auto dir = top;
    auto called = name;
    for (int depth = 0; depth < 6; ++depth) {
        if (is_mod(dir)) return {{dir, id_of(dir, called)}};
        auto below = children(dir, true);
        for (auto& d : below)
            if (is_mod(d)) r.push_back({d, id_of(d, text(d.filename()))});
        if (!r.empty() || below.size() != 1) return r;
        dir = below[0], called = text(dir.filename()); // folders in folders
    }
    return r;
}
static std::string plain_stem(const fs::path& archive) { // "Dock crane-12-1-0-1700000000.zip", as Nexus names downloads
    auto s = text(archive.stem());
    if (s.ends_with(".tar")) s.resize(s.size() - 4);
    for (size_t i = 1; i + 1 < s.size(); ++i)
        if ((s[i] == '-' || s[i] == ' ' || s[i] == '_') &&
            ((s[i + 1] >= '0' && s[i + 1] <= '9') ||
                (s[i + 1] == 'v' && i + 2 < s.size() && isdigit((unsigned char)s[i + 2]))))
            return s.substr(0, i);
    return s;
}
// A .pak mod made for Content\Paks, for DML or for UE4SS's LogicMods. In a mod folder of its own it can be switched on and
// off like the others, and Keel starts its Blueprint. Nothing in it is changed.
static bool adopt_paks(const fs::path& in, const std::string& archive, const fs::path& to, Found& found) {
    std::vector<fs::path> paks;
    bool logic = false;
    for (auto& e : tree(in)) {
        auto ending = e.rel.extension().wstring();
        if (same(ending, L".dll") || same(ending, L".lua") || same(ending, L".exe")) return false;
        if (same(ending, L".pak")) paks.push_back(e.path);
        for (auto& part : e.rel) {
            if (same(part.wstring(), L"LogicMods")) logic = true;
            if (same(part.wstring(), L"dml"))
                throw Error(
                    "This is DML itself, another mod loader. Unpack it into Voyage\\Content\\Paks. It can be used "
                    "next to Keel.");
        }
    }
    if (paks.empty()) return false;
    for (auto& p : paks)
        if (p.parent_path() != paks[0].parent_path())
            throw Error("There are .pak files in several folders of it, perhaps to choose from. Unpack it and install "
                        "the folder you want: keelctl install <folder>");
    auto id = paks.size() == 1 ? text(paks[0].stem()) : plain_stem(util::widen(archive + ".zip"));
    if (id.ends_with("_P")) id.resize(id.size() - 2);
    for (auto& c : id)
        if (std::string_view("=;#[],").find(c) != std::string_view::npos) c = '_';
    if (!usable_id(id)) return false;
    auto dir = to / util::widen(id);
    make_folder(dir / "paks");
    for (auto& p : paks)
        for (auto ending : {L".pak", L".utoc", L".ucas"}) {
            auto from = p;
            std::error_code ec;
            if (fs::exists(from.replace_extension(ending), ec)) fs::copy_file(from, dir / "paks" / from.filename());
        }
    util::write_file((dir / "mod.ini").wstring(),
        "# Made by keelctl: this mod was not made for Keel\n[mod]\nname = " + id +
            "\nabout = " + (logic ? "Blueprint mod" : "Mod with .pak files") + ", installed from " + archive + "\n");
    found = {dir, id};
    return true;
}
static Error nothing_in(const fs::path& dir) {
    bool pak = false, lua = false, keel = false;
    for (auto& e : tree(dir)) {
        auto n = e.rel.filename().wstring();
        pak |= same(e.rel.extension().wstring(), L".pak");
        lua |= same(n, L"main.lua") || same(n, L"UE4SS.dll");
        keel |= same(n, L"dsound.dll") || same(n, L"keel.dll");
    }
    if (keel) return Error("This is Keel itself, not a mod. Unpack it into the game folder.");
    if (lua) return Error("This looks like a mod for UE4SS. It needs UE4SS; Keel cannot run it.");
    if (pak)
        return Error("There are .pak files but no Keel mod in it. It is meant for another mod loader, or for "
                     "Content\\Paks; see where you got it.");
    return Error("There is no Keel mod in it.");
}

static bool compiled(const fs::path& obj) { // .obj is also the ending of 3D models, which are plain text
    unsigned char b[4]{};
    if (FILE* f = _wfsopen(obj.c_str(), L"rb", _SH_DENYNO)) {
        fread(b, 1, sizeof b, f);
        fclose(f);
    }
    const int machine = b[0] | b[1] << 8;
    return machine == IMAGE_FILE_MACHINE_AMD64 || machine == IMAGE_FILE_MACHINE_I386 ||
           (!machine && b[2] == 0xFF && b[3] == 0xFF); // made with /GL or /bigobj
}
bool for_players(const Entry& e) {
    auto n = text(e.rel.filename());
    if (n.starts_with(".")) return false;
    if (GetFileAttributesW(e.path.c_str()) & FILE_ATTRIBUTE_HIDDEN) return false;
    auto in = [&](const std::string& s, std::initializer_list<const char*> l) {
        return std::any_of(l.begin(), l.end(), [&](auto x) { return same(s, x); });
    };
    if (e.dir) {
        if (e.rel.has_parent_path()) return true; // only the folders at the top have a known meaning
        if (in(n, {"build", "out", "obj", "tests", "tools", "docs", "sdk", "cmake"})) return false;
        if (!in(n, {"src", "source"})) return true;
        auto all = tree(e.path); // a Lua mod may well keep its scripts there
        return std::any_of(all.begin(), all.end(), [](auto& x) { return same(x.path.extension().wstring(), L".lua"); });
    }
    if (in(n, {"CMakeLists.txt", "CMakePresets.json", "CMakeUserPresets.json", "desktop.ini", "Thumbs.db"}))
        return false;
    if (same(e.rel.extension().wstring(), L".obj")) return !compiled(e.path);
    return !in(text(e.rel.extension()), {".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".rc", ".def", ".pdb", ".ilk",
                                            ".lib", ".exp", ".sln", ".vcxproj", ".filters", ".user", ".tmp"});
}

// ---------------------------------------------------------------- putting it in place
static fs::path trash_name(const std::string& id, const std::string& version) {
    return util::widen(
        id + "-" + (manifest::parse_version(version) && !bad_name(util::widen(version)) ? version : "unknown"));
}
static Installed put(const Game& g, const Found& f, const fs::path& staging) {
    Installed r;
    r.mod = look(f.folder, f.id), r.left_out = f.left_out;
    for (auto& x : check(f.folder, f.id)) r.warnings.push_back(x.text);
    auto all = list(g);
    auto old = std::find_if(all.begin(), all.end(), [&](auto& m) { return same(m.id, f.id); });
    auto to = g.root / "mods" / util::widen(f.id);
    fs::path bin = g.root / "state" / "trash", away, spare = staging / "spare";
    std::error_code ec;
    if (old != all.end()) to = old->folder;
    const bool there = fs::exists(to, ec), running = g.running();
    if (is_link(to))
        throw Error(text(to) + " is a link to another folder, so it was left alone. Remove the link first.");
    if (old != all.end()) {
        r.previous = old->info.version.empty() ? "unknown" : old->info.version;
        if (old->paks && running)
            throw Error("Close the game first: it is using the .pak files of " + old->info.name + ".");
        auto a = manifest::parse_version(old->info.version), b = manifest::parse_version(r.mod.info.version);
        if (a && b && manifest::compare(*b, *a) < 0)
            r.warnings.push_back("This is older than the version you had, " + old->info.version + ".");
        r.kept = rescue_settings(g, *old, f.folder);
    }
    if (there) {
        away = bin / trash_name(f.id, r.previous);
        make_folder(bin);
        if (fs::exists(away, ec) && !move_folder(away, spare))
            throw Error(text(away) + " is in use. Close programs that show this folder, then try again.");
        if (!move_folder(to, away)) {
            move_folder(spare, away);
            throw Error("The installed version could not be replaced: one of its files is in use. Close the game and "
                        "other programs that show the folder, then try again. Nothing was changed.");
        }
    }
    auto place = g.root / "mods" / util::widen(f.id);
    make_folder(place.parent_path());
    if (!move_folder(f.folder, place)) {
        bool back = !there || move_folder(away, to);
        if (there && back) move_folder(spare, away);
        throw Error(back ? "The mod could not be put into " + text(place.parent_path()) +
                               ". Is the game folder write-protected? Nothing was changed."
                         : "The mod could not be put into place, and the old version could not be put back. It is in " +
                               text(away) + ".");
    }
    for (auto& d : children(bin, true)) // one old version of each mod is enough
        if (there && d != away) {
            auto n = text(d.filename());
            if (n.size() > f.id.size() + 1 && same(n.substr(0, f.id.size() + 1), f.id + "-") &&
                (n.ends_with("-unknown") || manifest::parse_version(n.substr(f.id.size() + 1))))
                remove_tree(d);
        }
    remember_shipped(g, f.id, place);

    if (r.mod.code)
        r.warnings.push_back(
            "It has a DLL: an ordinary program with full access to your PC. Only keep it if you trust its author.");
    if (g.keel().empty()) r.warnings.push_back("Keel itself is not installed in the game yet, so no mod will run.");
    if (running && r.mod.paks) r.warnings.push_back("Restart the game to load its .pak files.");
    for (auto& p : children(to / "paks", false))
        for (auto other : {L"LogicMods", L"~mods"})
            if (same(p.extension().wstring(), L".pak") &&
                fs::exists(
                    g.root.parent_path().parent_path().parent_path() / "Content" / "Paks" / other / p.filename(), ec))
                r.warnings.push_back(text(p.filename()) + " is in Content\\Paks\\" + util::narrow(other) +
                                     " as well. Take it away there, or it cannot be switched off here.");
    for (auto& m : list(g))
        if (same(m.id, f.id)) {
            if (!m.enabled)
                r.warnings.push_back("It is switched off. Switch it on with: keelctl enable " + m.id);
            else if (!m.problem.empty() && !running)
                r.warnings.push_back("It cannot run yet: it " + m.problem + ".");
        }
    return r;
}
std::vector<Installed> install(const Game& g, const fs::path& given,
    const std::function<bool(const std::vector<std::string>&)>& many, bool dlls, Limits limit) {
    std::error_code ec;
    auto what = fs::absolute(given, ec).lexically_normal();
    if (!what.has_filename()) what = what.parent_path();
    if (!fs::exists(what, ec)) throw Error("There is no file or folder " + text(what) + ".");
    Lock lock(g.root);
    remove_tree(g.root / "state" / "staging"); // whatever an interrupted installation left
    Scratch work(g.root / "state" / "staging");
    auto in = work.dir / "in";
    std::vector<Found> found;
    if (fs::is_directory(what, ec)) {
        auto rel = what.lexically_relative(g.root / "mods");
        if (!rel.empty() && *rel.begin() != "..") throw Error(text(what) + " is in keel\\mods already.");
        found = find_mods(what, text(what.filename()));
        if (Found f; found.empty() && adopt_paks(what, text(what.filename()), work.dir / "made", f)) found.push_back(f);
        if (found.empty()) throw nothing_in(what);
        for (auto& f : found) {
            f.folder = finished(f.folder, f.id);
            uint64_t n = 0;
            for (auto& e : tree(f.folder, limit.files)) n += e.size;
            if (n > limit.bytes)
                throw Error(text(f.folder) + " is larger than " + std::to_string(limit.bytes >> 20) +
                            " MB. That is not a mod for this game.");
            auto copy = in / f.folder.filename();
            copy_tree(f.folder, copy, [&](const Entry& e) {
                bool keep = for_players(e);
                if (!keep) f.left_out.push_back(text(e.rel) + (e.dir ? "\\" : ""));
                return keep;
            });
            f.folder = copy;
        }
    } else {
        unpack(what, in, limit);
        found = find_mods(in, plain_stem(what));
        if (Found f; found.empty() && adopt_paks(in, text(what.stem()), work.dir / "made", f)) found.push_back(f);
        if (found.empty()) throw nothing_in(in);
    }
    std::vector<std::string> ids;
    for (auto& f : found) {
        if (std::any_of(ids.begin(), ids.end(), [&](auto& x) { return same(x, f.id); }))
            throw Error("The mod " + f.id + " is in it twice.");
        ids.push_back(f.id);
    }
    if (ids.size() > 1 && !many(ids)) {
        Error e("There are " + std::to_string(ids.size()) + " mods in it: " + join(ids) +
                ". Add --yes to install all of them.");
        e.mods = ids;
        throw e;
    }
    for (auto& f : found)
        for (auto& x : check(f.folder, f.id)) // all of them before the first one goes in
            if (x.level == Finding::Useless) throw Error(f.id + " was not installed. " + x.text);
    if (!dlls) {
        std::vector<NeedsConsent::Program> programs;
        std::vector<std::string> names;
        for (auto& f : found) {
            std::vector<std::string> files;
            for (auto& e : tree(f.folder))
                if (!e.dir && same(e.rel.extension().wstring(), L".dll")) files.push_back(text(e.rel));
            if (files.empty()) continue;
            auto c = look(f.folder, f.id);
            programs.push_back({f.id, c.info.name, c.info.version, files});
            names.push_back(f.id);
        }
        if (!programs.empty()) {
            NeedsConsent e("Nothing was installed. There is a DLL in " + join(names) +
                           ": an ordinary program with full access to this PC. Add --allow-dll to install it, if you "
                           "trust whoever made it.");
            e.programs = programs;
            throw e;
        }
    }
    std::vector<Installed> r;
    for (auto& f : found) try {
            Scratch own(work.dir);
            r.push_back(put(g, f, own.dir));
        } catch (Error& e) {
            if (r.empty()) throw;
            std::vector<std::string> done;
            for (auto& x : r) done.push_back(x.mod.id);
            throw Error(std::string(e.what()) + " Already installed: " + join(done) + ".");
        }
    return r;
}
} // namespace manager
