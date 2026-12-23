#include "check.h"
#include "settings.h"
#include "util.h"
#include <windows.h>
#include <algorithm>
#include <map>
#include <set>

namespace manager {
bool usable_id(std::string_view id) {
    return !id.empty() && id.size() <= 60 && id.find_first_of("=;#[],") == id.npos && !bad_name(util::widen(id));
}
static bool any_with(const fs::path& dir, const wchar_t* ending) {
    auto all = children(dir, false);
    return std::any_of(all.begin(), all.end(), [&](auto& f) { return same(f.extension().wstring(), ending); });
}
Contents look(const fs::path& dir, const std::string& id) {
    Contents c;
    std::error_code ec;
    auto ini = util::read_file(dir / "mod.ini");
    c.id = id, c.info = manifest::read(ini, id);
    auto all = util::parse_ini(ini);
    c.game = all["mod.game"];
    c.code = fs::is_regular_file(dir / (util::widen(id) + L".dll"), ec);
    c.script = fs::is_regular_file(dir / "main.lua", ec);
    c.content = any_with(dir / "content", L".ini");
    c.paks = fs::is_directory(dir / "paks", ec);
    std::vector<std::string> bad;
    c.settings = (int)settings::parse(util::read_file(dir / "settings.ini"), bad).size();
    return c;
}

bool Dll::keel_mod() const {
    auto in = [&](const char* n) { return std::find(exports.begin(), exports.end(), n) != exports.end(); };
    return in("keel_mod_api") && in("keel_mod_load");
}
Dll read_dll(const fs::path& p) {
    Dll r;
    const auto f = util::read_file(p);
    auto at = [&]<class T>(uint64_t o, T& v) { // the file may be cut short or made to confuse
        if (o > f.size() || f.size() - o < sizeof v) return false;
        memcpy(&v, f.data() + o, sizeof v);
        return true;
    };
    IMAGE_DOS_HEADER dos;
    IMAGE_FILE_HEADER h;
    DWORD sign;
    IMAGE_OPTIONAL_HEADER64 opt;
    if (!at(0, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 || !at(dos.e_lfanew, sign) ||
        sign != IMAGE_NT_SIGNATURE || !at(dos.e_lfanew + 4ull, h))
        return r;
    r.readable = (h.Characteristics & IMAGE_FILE_DLL) != 0;
    const uint64_t o = dos.e_lfanew + 4ull + sizeof h;
    r.x64 = h.Machine == IMAGE_FILE_MACHINE_AMD64 && at(o, opt) && opt.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    if (!r.x64) return r;
    std::vector<IMAGE_SECTION_HEADER> sections(h.NumberOfSections);
    for (size_t i = 0; i < sections.size(); ++i)
        if (!at(o + h.SizeOfOptionalHeader + i * sizeof(IMAGE_SECTION_HEADER), sections[i])) return r;
    auto raw = [&](uint32_t rva) -> uint64_t {
        for (auto& s : sections)
            if (rva >= s.VirtualAddress && rva - s.VirtualAddress < s.SizeOfRawData)
                return (uint64_t)rva - s.VirtualAddress + s.PointerToRawData;
        return UINT64_MAX;
    };
    auto name = [&](uint32_t rva) {
        std::string s;
        for (uint64_t a = raw(rva); a < f.size() && f[a] && s.size() < 512; ++a) s += f[a];
        return s;
    };
    IMAGE_EXPORT_DIRECTORY e;
    if (auto d = opt.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT]; d.VirtualAddress && at(raw(d.VirtualAddress), e))
        for (DWORD i = 0, n; i < (std::min)(e.NumberOfNames, 65536ul) && at(raw(e.AddressOfNames) + i * 4ull, n); ++i)
            r.exports.push_back(name(n));
    IMAGE_IMPORT_DESCRIPTOR m;
    if (auto d = opt.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT]; d.VirtualAddress)
        for (int i = 0; i < 4096 && at(raw(d.VirtualAddress) + i * sizeof m, m) && m.Name; ++i) {
            auto n = name(m.Name);
            std::transform(
                n.begin(), n.end(), n.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; });
            r.imports.push_back(n);
        }
    return r;
}
bool mentions(const fs::path& p, std::string_view s) {
    auto f = util::read_file(p);
    std::string wide;
    for (char c : s) (wide += c) += '\0';
    return f.find(s) != f.npos || f.find(wide) != f.npos;
}

static void check_dlls(const fs::path& dir, const Contents& c, std::vector<Finding>& r) {
    auto say = [&](Finding::Level l, std::string s) { r.push_back({l, std::move(s)}); };
    for (auto& p : children(dir, false)) {
        if (!same(p.extension().wstring(), L".dll")) continue;
        auto n = text(p.filename());
        auto d = read_dll(p);
        if (!same(text(p.stem()), c.id)) { // something the mod brings along, or a wrong name
            if (d.keel_mod())
                say(Finding::Mistake, n + " is never loaded: the DLL of this mod must be called " + c.id + ".dll.");
            continue;
        }
        if (!d.readable)
            say(Finding::Useless, n + " is not a DLL, or it is damaged.");
        else if (!d.x64)
            say(Finding::Useless, n + " was not built for 64-bit Windows (x64), the game cannot load it.");
        else if (!d.keel_mod())
            say(Finding::Useless,
                n + " is not a Keel mod: it lacks KEEL_MOD. If it was made for another mod loader, it needs that one.");
        for (auto& i : d.imports)
            if (i.starts_with("vcruntime140d") || i.starts_with("msvcp140d") || i == "ucrtbased.dll") {
                say(Finding::Mistake,
                    n + " is a debug build. It starts only on PCs with Visual Studio; build it as Release.");
                break;
            }
    }
}
std::vector<Finding> check(const fs::path& dir, const std::string& id) {
    std::vector<Finding> r;
    auto say = [&](Finding::Level l, std::string s) { r.push_back({l, std::move(s)}); };
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return say(Finding::Useless, "There is no folder " + text(dir) + "."), r;
    if (!usable_id(id))
        say(Finding::Useless,
            "'" + id +
                "' cannot be the id of a mod. It may have up to 60 characters, none of = ; # [ ] or a "
                "comma, and must be a name Windows allows for a folder.");
    auto c = look(dir, id);
    if (!fs::exists(dir / "mod.ini", ec))
        say(Finding::Note, "There is no mod.ini, so players see neither a version nor an author.");
    else {
        auto ini = util::parse_ini(util::read_file(dir / "mod.ini"));
        if (auto& own = ini["mod.id"]; !own.empty() && !same(own, id))
            say(Finding::Useless,
                "mod.ini says id = " + own + ", but the folder is called " + id + ". They must be equal.");
        if (c.info.version.empty())
            say(Finding::Note,
                "mod.ini has no version. Without one, updates and other mods cannot tell what is installed.");
        for (auto& p : c.info.problems) say(Finding::Mistake, "mod.ini, " + p);
    }
    if (!c.anything()) {
        say(Finding::Useless,
            "There is nothing to run: no " + id + ".dll, no main.lua, no content\\*.ini and no paks folder.");
        if (fs::exists(dir / "CMakeLists.txt", ec) || any_with(dir, L".cpp"))
            say(Finding::Note, "This is the source of a mod. Build it first.");
    }
    if (c.code && c.script) say(Finding::Mistake, "There is both a " + id + ".dll and a main.lua. Keep one of them.");
    if (c.script && util::read_file(dir / "main.lua").starts_with("\x1bLua"))
        say(Finding::Useless, "main.lua is compiled. Keel only runs readable Lua.");
    check_dlls(dir, c, r);

    std::vector<std::string> bad;
    auto all = settings::parse(util::read_file(dir / "settings.ini"), bad);
    for (auto& b : bad) say(Finding::Mistake, "settings.ini, " + b);
    auto config = util::parse_ini(util::read_file(dir / "config.ini"));
    for (auto& s : all)
        if (auto i = config.find(s.key); i != config.end())
            if (auto v = i->second; !settings::check(s, v))
                say(Finding::Mistake, "config.ini, " + s.key + " = " + i->second + " does not fit the type " +
                                          settings::type_name(s.type) + " in settings.ini.");

    int packs = 0;
    for (auto& e : tree(dir)) {
        auto n = text(e.rel), ending = text(e.rel.extension());
        if (e.link) say(Finding::Mistake, n + " is a link. Mods may only have real files and folders.");
        if (!plain(n))
            say(Finding::Mistake,
                "The name " + n +
                    " has letters that Windows' own unpacker cannot read. Use plain English letters, digits, - and _.");
        if (e.dir) continue;
        if (same(ending, ".exe") || same(ending, ".bat") || same(ending, ".cmd") || same(ending, ".ps1") ||
            same(ending, ".msi"))
            say(Finding::Note, "It has a program in it, " + n +
                                   ". Keel never starts it, and neither should you unless you know what it does.");
        auto top = e.rel.begin();
        if (!same(ending, ".pak") || !same(text(*top), "paks")) continue;
        ++packs;
        for (auto x : {L".utoc", L".ucas"})
            if (!fs::exists(fs::path(e.path).replace_extension(x), ec)) {
                say(Finding::Mistake,
                    n + " needs its .utoc and .ucas files next to it. The game ignores it without them.");
                break;
            }
    }
    if (c.paks && !packs) say(Finding::Mistake, "The paks folder has no .pak file in it.");
    return r;
}
fs::path finished(const fs::path& dir, const std::string& id) {
    std::error_code ec;
    auto n = util::widen(id), file = n + L".dll";
    auto made = dir / "build" / "mods" / n;
    return !fs::exists(dir / file, ec) && fs::exists(dir / "CMakeLists.txt", ec) && fs::exists(made / file, ec) ? made
                                                                                                                : dir;
}
bool has(const std::vector<Finding>& all, Finding::Level l) {
    return std::any_of(all.begin(), all.end(), [&](auto& f) { return f.level >= l; });
}
} // namespace manager
