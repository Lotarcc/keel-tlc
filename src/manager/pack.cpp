#include "pack.h"
#include "install.h"
#include "keel/version.h"
#include "util.h"
#include <windows.h>
#include <algorithm>

namespace manager {
void make_archive(const fs::path& folder, const std::vector<std::wstring>& names, const fs::path& given) {
    std::error_code ec;
    auto out = fs::absolute(given, ec);
    auto ending = out.extension().wstring();
    if (!same(ending, L".zip") && !same(ending, L".7z")) throw Error("The archive's name must end in .zip or .7z.");
    if (fs::is_directory(out, ec)) throw Error(text(out) + " is a folder. Give a file name.");
    if (!fs::exists(tar(), ec)) throw Error("Windows' own tar.exe is missing, so no archive can be made.");
    Scratch work(folder.parent_path()); // finished first, then moved to where it belongs
    auto own = L"archive" + ending;
    std::vector<std::wstring> args{L"-a", L"-cf", own, L"-C", L"../" + folder.filename().wstring()};
    args.insert(args.end(), names.begin(), names.end());
    if (auto a = run(tar(), args, work.dir); a.code)
        throw Error("The archive could not be made. " + std::string(util::trim(a.err)));
    make_folder(out.parent_path());
    if (!MoveFileExW((work.dir / own).c_str(), out.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED))
        throw Error(text(out) + " could not be written. Is it open somewhere?");
}
std::string id_of_folder(const fs::path& mod) {
    std::error_code ec;
    auto dir = fs::absolute(mod, ec).lexically_normal();
    if (!dir.has_filename()) dir = dir.parent_path();
    auto i = util::parse_ini(util::read_file(dir / "mod.ini"));
    return i["mod.id"].empty() ? text(dir.filename()) : i["mod.id"];
}
Packed pack(const fs::path& given, fs::path out, bool anyway) {
    Packed r;
    r.id = id_of_folder(given);
    std::error_code ec;
    if (!fs::is_directory(given, ec)) throw Error("There is no folder " + text(given) + ".");
    const auto mod = finished(given, r.id);
    if (!usable_id(r.id)) throw Error("'" + r.id + "' cannot be the id of a mod. Set id in mod.ini.");
    Scratch work(temp_folder());
    auto game = work.dir / "game", dir = game / "Voyage" / "Binaries" / "Win64" / "keel" / "mods" / util::widen(r.id);
    copy_tree(mod, dir, [&](const Entry& e) {
        bool keep = for_players(e);
        if (!keep) r.left_out.push_back(text(e.rel) + (e.dir ? "\\" : ""));
        return keep;
    });
    r.findings = check(dir, r.id); // of what players get, not of what lies around
    for (auto& f : r.findings)
        if (f.level == Finding::Useless || (f.level == Finding::Mistake && !anyway))
            throw Error(
                "Not packed. " + f.text + (f.level == Finding::Mistake ? " Add --yes to pack it all the same." : ""));
    for (auto& e : tree(dir)) {
        if (!plain(text(e.rel)))
            throw Error(
                "Not packed. The name " + text(e.rel) + " has letters that Windows' own tar.exe cannot handle.");
        if (!e.dir) r.files.push_back(text(e.rel));
    }
    std::sort(r.files.begin(), r.files.end());
    r.version = look(dir, r.id).info.version;
    if (out.empty()) out = util::widen(r.id + (manifest::parse_version(r.version) ? "-" + r.version : "") + ".zip");
    r.file = fs::absolute(out, ec).lexically_normal();
    make_archive(game, {L"Voyage"}, r.file);
    return r;
}

// ---------------------------------------------------------------- a new mod
static const char* MOD_INI = R"([mod]
name = @NAME@
version = 0.1.0
author =
about = What it does, in one or two sentences.
license = MIT
keel = @KEEL@
)";
static const char* SETTINGS = R"(# Shown in the game's Mods menu and in the manager. One section for each setting.
[greeting]
type = text
default = Hello from @NAME@
name = Greeting
about = Written to keel.log when the mod starts.
)";
static const char* CPP = R"(#include <keel/keel.hpp>

KEEL_MOD {
    keel::log(keel::config("greeting"));
    keel::on_world([](keel::Object world) { keel::log("the world is now " + (world ? world.name() : std::string("none"))); });
}
)";
static const char* CMAKE = R"(cmake_minimum_required(VERSION 3.21)
project(@NAME@ LANGUAGES CXX)

set(KEEL_SDK "$ENV{KEEL_SDK}" CACHE PATH "Folder of the unpacked Keel SDK, the one with include and sdk in it")
find_package(Keel @KEEL@ CONFIG REQUIRED PATHS "${KEEL_SDK}/sdk" NO_DEFAULT_PATH)
keel_add_mod(@NAME@ SOURCES @NAME@.cpp)
)";
static const char* LUA = R"(-- Saved changes are loaded into the running game at once.
keel.log(keel.config("greeting"))
keel.on_world(function(world)
    keel.log("the world is now " .. (world and keel.name(world) or "none"))
end)
)";
static const char* CONTENT = R"(# An edit changes something the game has; += adds to a number or a list.
[edit DA_Consumable_Battery]
MaxStackCount += 1
)";
static std::string filled(std::string s, const std::string& id) {
    auto keel = std::to_string(KEEL_VERSION_MAJOR) + "." + std::to_string(KEEL_VERSION_MINOR);
    for (auto& [from, to] : {std::pair<std::string, std::string>{"@NAME@", id}, {"@KEEL@", keel}})
        for (size_t i = 0; (i = s.find(from, i)) != s.npos; i += to.size()) s.replace(i, from.size(), to);
    return s;
}
fs::path make_new(const std::string& id, Kind kind, const fs::path& in, const fs::path& templates) {
    auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    if (!usable_id(id) || !letter(id[0]) ||
        !std::all_of(id.begin(), id.end(), [&](char c) { return letter(c) || c == '_' || (c >= '0' && c <= '9'); }))
        throw Error("'" + id +
                    "' does not work as a name. Use up to 60 English letters, digits and _, starting with a letter, "
                    "for example MyFirstMod.");
    std::error_code ec;
    auto dir = (fs::absolute(in.empty() ? fs::path(".") : in, ec) / util::widen(id)).lexically_normal();
    if (fs::exists(dir, ec)) throw Error(text(dir) + " is there already.");
    std::vector<std::pair<fs::path, std::string>> files;
    if (auto from = templates / (kind == Kind::Cpp      ? "cpp"
                                    : kind == Kind::Lua ? "lua"
                                                        : "content");
        fs::is_directory(from, ec)) {
        for (auto& e : tree(from))
            if (!e.dir) files.push_back({util::widen(filled(text(e.rel), id)), util::read_file(e.path)});
    } else {
        files.push_back({"mod.ini", MOD_INI});
        if (kind != Kind::Content) files.push_back({"settings.ini", SETTINGS});
        if (kind == Kind::Lua) files.push_back({"main.lua", LUA});
        if (kind == Kind::Content) files.push_back({fs::path("content") / (id + ".ini"), CONTENT});
        if (kind == Kind::Cpp) files.push_back({id + ".cpp", CPP}), files.push_back({"CMakeLists.txt", CMAKE});
    }
    for (auto& [name, body] : files) {
        make_folder((dir / name).parent_path());
        if (!util::write_file(dir / name, filled(body, id))) throw Error(text(dir / name) + " could not be written.");
    }
    return dir;
}
} // namespace manager
