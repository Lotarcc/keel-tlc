// Offline tests of the manager and the command line. Everything happens in a temporary folder with a made-up game in it.
#include "check.h"
#include "cli.h"
#include "install.h"
#include "json.h"
#include "report.h"
#include "util.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <thread>

using namespace manager;
namespace {
void (*expect)(const char*, bool);
bool in(const std::string& s, std::string_view what) { return s.find(what) != s.npos; }

// ---------------------------------------------------------------- made-up files
void write(const fs::path& p, std::string_view s) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    util::write_file(p, s);
}
std::string dll(std::vector<std::string> exports, bool x64 = true,
    const std::string& import = "") { // just enough of a DLL to be read
    std::string f(0x400, 0);
    auto put = [&](size_t at, const auto& v) {
        if (f.size() < at + sizeof v) f.resize(at + sizeof v);
        memcpy(f.data() + at, &v, sizeof v);
    };
    IMAGE_DOS_HEADER dos{};
    dos.e_magic = IMAGE_DOS_SIGNATURE, dos.e_lfanew = 0x80;
    put(0, dos), put(0x80, IMAGE_NT_SIGNATURE);
    IMAGE_FILE_HEADER h{};
    h.Machine = x64 ? IMAGE_FILE_MACHINE_AMD64 : IMAGE_FILE_MACHINE_I386;
    h.NumberOfSections = 1, h.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER64),
    h.Characteristics = IMAGE_FILE_DLL;
    IMAGE_OPTIONAL_HEADER64 o{};
    o.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    o.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress = 0x1000;
    if (!import.empty()) o.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress = 0x1100;
    IMAGE_SECTION_HEADER s{};
    s.VirtualAddress = 0x1000, s.PointerToRawData = 0x400, s.SizeOfRawData = 0x1000;
    put(0x84, h), put(0x84 + sizeof h, o), put(0x84 + sizeof h + sizeof o, s);
    f.resize(0x1400);
    IMAGE_EXPORT_DIRECTORY e{};
    e.NumberOfNames = (DWORD)exports.size(), e.AddressOfNames = 0x1040;
    put(0x400, e);
    DWORD at = 0x1200;
    for (size_t i = 0; i < exports.size(); ++i) {
        put(0x440 + i * 4, at);
        memcpy(f.data() + at - 0x1000 + 0x400, exports[i].data(), exports[i].size());
        at += (DWORD)exports[i].size() + 1;
    }
    if (!import.empty()) {
        IMAGE_IMPORT_DESCRIPTOR d{};
        d.Name = 0x1300;
        put(0x500, d);
        memcpy(f.data() + 0x700, import.data(), import.size());
    }
    return f;
}
const std::string KEEL_DLL = dll({"keel_mod_api", "keel_mod_load"});

struct Packed_file {
    std::string name, body;
    uint32_t mode = 0;     // unix, for links
    uint32_t claims = ~0u; // size the list gives
};
std::string zip(
    const std::vector<Packed_file>& files) { // stored; written here because no honest tool makes the bad ones
    std::string out, dir;
    auto num = [](std::string& s, uint32_t v, int bytes) {
        while (bytes--) s += (char)v, v >>= 8;
    };
    for (auto& f : files) {
        uint32_t crc = ~0u;
        for (unsigned char c : f.body) {
            crc ^= c;
            for (int i = 0; i < 8; ++i) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
        }
        const uint32_t at = (uint32_t)out.size(), size = f.claims == ~0u ? (uint32_t)f.body.size() : f.claims;
        std::string common;
        num(common, 20, 2), num(common, 0x800, 2), num(common, 0, 2), num(common, 0x5C215000, 4), num(common, ~crc, 4);
        num(common, (uint32_t)f.body.size(), 4), num(common, size, 4), num(common, (uint32_t)f.name.size(), 2),
            num(common, 0, 2);
        (out += std::string("PK\3\4", 4)) += common + f.name + f.body;
        dir += std::string("PK\1\2", 4);
        num(dir, 0x314, 2);
        dir += common;
        num(dir, 0, 2), num(dir, 0, 2), num(dir, 0, 2), num(dir, f.mode << 16, 4), num(dir, at, 4);
        dir += f.name;
    }
    const auto at = (uint32_t)out.size();
    out += dir + std::string("PK\5\6\0\0\0\0", 8);
    num(out, (uint32_t)files.size(), 2), num(out, (uint32_t)files.size(), 2), num(out, (uint32_t)dir.size(), 4),
        num(out, at, 4), num(out, 0, 2);
    return out;
}
std::string tar_with(const std::string& name, char type, const std::string& target, const std::string& owner = "") {
    std::string h(512, 0);
    h.replace(0, name.size(), name), h.replace(100, 7, "0000644"), h.replace(108, 7, "0000000"),
        h.replace(116, 7, "0000000");
    h.replace(124, 11, "00000000000"), h.replace(136, 11, "00000000000"), h[156] = type;
    h.replace(157, target.size(), target),
        h.replace(257, 8,
            std::string("ustar\0"
                        "00",
                8)),
        h.replace(265, owner.size(), owner);
    h.replace(148, 8, 8, ' ');
    unsigned sum = 0;
    for (unsigned char c : h) sum += c;
    char b[9];
    snprintf(b, sizeof b, "%06o", sum);
    h.replace(148, 7, b, 7);
    return h + std::string(1024, 0);
}

void junction(fs::path link, fs::path to) {
    run(tar().parent_path() / "cmd.exe",
        {L"/c", L"mklink", L"/J", link.make_preferred().wstring(), to.make_preferred().wstring()}, temp_folder());
}

// ---------------------------------------------------------------- a made-up game
struct Fake {
    Scratch top{temp_folder()};
    fs::path folder = top.dir / L"Игры 1/steamapps/common/Voyage", win64 = folder / "Voyage/Binaries/Win64",
             root = win64 / "keel", home = top.dir / "Local/Voyage";
    bool yes = false; // what the person at the keyboard says
    int asked = 0;
    Fake() {
        write(win64 / "KeelTest-Win64-Shipping.exe", "x");
        write(win64 / "dsound.dll", "xx keel\\keel.dll xx");
        write(root / "keel.dll", KEEL_DLL);
        for (auto d : {"mods", "config"}) make_folder(root / d);
        make_folder(folder / "Voyage/Content/Paks");
    }
    Reply cli(std::vector<std::wstring> a) {
        a.insert(a.end(), {L"--game", folder.wstring()});
        World w{{top.dir / "tools", {}, {}}, home, [&](const std::string&) { return ++asked, yes; }};
        return command_line(std::move(a), std::move(w));
    }
    std::string says(std::vector<std::wstring> a) {
        auto r = cli(std::move(a));
        return std::to_string(r.code) + " " + r.out + r.err;
    }
    std::string json(std::vector<std::wstring> a) {
        a.push_back(L"--json");
        auto r = cli(std::move(a));
        return r.err.empty() ? r.out : "not only JSON: " + r.err;
    }
    std::wstring archive(const wchar_t* name, std::string_view body) {
        write(top.dir / name, body);
        return (top.dir / name).wstring();
    }
    std::string body(const char* rel) { return util::read_file(root / rel); }
    bool there(const fs::path& rel) {
        std::error_code ec;
        return fs::exists(root / rel, ec);
    }
    size_t left_in(const char* rel) { return children(root / rel, true).size() + children(root / rel, false).size(); }
};
// "Runs" the made-up game: a harmless program of Windows under the game's name
struct Running {
    PROCESS_INFORMATION pi{};
    explicit Running(const Fake& f) {
        wchar_t s[MAX_PATH];
        GetSystemDirectoryW(s, MAX_PATH);
        auto exe = f.win64 / "KeelTest-Win64-Shipping.exe";
        CopyFileW((fs::path(s) / "ping.exe").c_str(), exe.c_str(), FALSE);
        std::wstring line = L"game -n 60 127.0.0.1";
        STARTUPINFOW si{sizeof si};
        CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    }
    ~Running() {
        TerminateProcess(pi.hProcess, 0);
        WaitForSingleObject(pi.hProcess, 5000);
        CloseHandle(pi.hProcess), CloseHandle(pi.hThread);
    }
};

// ---------------------------------------------------------------- the tests
void test_names() {
    bool good = true, bad = true;
    for (auto s : {"A/mod.ini", "./A/b.txt", "A/", "A\\b", "A/com.txt", "A/console.txt", "A/.hidden"})
        good &= bad_path(s).empty();
    for (auto s : {"", "/a", "\\a", "C:\\a", "C:a", "a:b", "../a", "a/../b", "a\\..\\..\\b", "a/nul", "NUL.txt",
             "a/Com1.ini", "lpt9", "a/b ", "a/b.", "a?b", "a\1b", "a/con .txt", "COM\xC2\xB9"})
        bad &= !bad_path(s).empty();
    expect("cli: ordinary paths are fine", good);
    expect("cli: paths that lead elsewhere are refused", bad);
    expect("cli: json",
        json::Object()
                .put("a", "\"\\\n\1\xFF")
                .put("b", true)
                .put("c", 0.5)
                .put("d", std::vector<std::string>{"x", "y"})
                .put("e", uint64_t(5))
                .done()
                .text == "{\"a\":\"\\\"\\\\\\n\\u0001\xEF\xBF\xBD\",\"b\":true,\"c\":0.5,\"d\":[\"x\",\"y\"],\"e\":5}");
}
void test_finding_the_game() {
    Fake f;
    auto steam = f.top.dir / "Steam";
    write(
        steam / "steamapps/libraryfolders.vdf",
        "\"libraryfolders\"\n{\n \"0\"\n {\n  \"path\"\t\t\"C:\\\\Nowhere\"\n }\n \"1\"\n {\n  \"path\"\t\t\"" +
            [&] {
                std::string s;
                for (char c : text(f.top.dir / L"Игры 1")) s += c == '\\' ? "\\\\" : std::string(1, c);
                return s;
            }() +
            "\"\n }\n}\n");
    auto found = [](const Places& p) {
        try {
            auto g = Game::find(p);
            return g.store + "|" + text(g.folder.filename());
        } catch (const Error& e) { return std::string(e.what()); }
    };
    expect("cli: finds the game in a second Steam library", found({f.top.dir, {steam}, {}}) == "steam|Voyage");
    expect("cli: finds the game around itself", found({f.root, {}, {}}) == "steam|Voyage");
    auto epic = f.top.dir / "Epic/Caretaker";
    write(epic / "Voyage/Binaries/Win64/Voyage-Win64-Shipping.exe", "x");
    make_folder(epic / ".egstore");
    std::string s;
    for (char c : text(epic)) s += c == '\\' ? "\\\\" : std::string(1, c);
    write(f.top.dir / "Manifests/a.item", "{\n\t\"InstallLocation\": \"" + s + "\",\n}");
    write(f.top.dir / "Manifests/b.item", "{ broken");
    expect("cli: finds the game through Epic's launcher",
        found({f.top.dir, {}, f.top.dir / "Manifests"}) == "epic|Caretaker");
    expect("cli: says how to go on when the game is not found", in(found({f.top.dir, {}, {}}), "--game"));
    bool all = true;
    for (auto& p : {f.folder, f.folder / "Voyage", f.win64, f.root, fs::path(f.folder.wstring() + L"\\")})
        all &= Game::at(p).root == f.root;
    expect("cli: any folder of the game will do", all);
    expect(
        "cli: where", in(f.json({L"where"}), "\"installed\":true,\"store\":\"steam\"") && f.cli({L"where"}).code == 0);
}
void test_install() {
    Fake f;
    auto list_ids = [&] {
        std::string s;
        for (auto& m : list(Game::at(f.folder))) s += m.id + " " + m.info.version + ";";
        return s;
    };
    const std::string base = "Voyage/Binaries/Win64/keel/mods/Crane/";
    auto a = f.archive(L"Crane v1.zip",
        zip({{base + "mod.ini", "[mod]\nname = Dock crane\nversion = 1.0\n"}, {base + "Crane.dll", KEEL_DLL},
            {base + "config.ini", "[speed]\ntravel = 600\nlift = 1\n"}, {"readme.txt", "hi"}}));
    auto s = f.json({L"install", a, L"--allow-dll"});
    expect("cli: installs an archive laid out from the game folder",
        in(s, "{\"ok\":true,\"id\":\"Crane\",\"name\":\"Dock "
              "crane\",\"version\":\"1.0\",\"previous\":\"\",\"code\":true") &&
            list_ids() == "Crane 1.0;");
    expect("cli: says that there is a DLL in it", in(s, "full access to your PC"));
    expect("cli: leaves nothing behind", f.left_in("state/staging") == 0 && !f.there("state/manager.lock"));

    // the player edits the config of the mod, then a new version comes, this time with just its folder
    write(f.root / "mods/Crane/config.ini", "[speed]\ntravel = 900\nlift = 1\n");
    auto b = f.archive(
        L"b.zip", zip({{"Crane/mod.ini", "[mod]\nname = Dock crane\nversion = 1.1\n"}, {"Crane/Crane.dll", KEEL_DLL},
                      {"Crane/config.ini", "[speed]\ntravel = 500\nlift = 2\n"}}));
    s = f.json({L"install", b, L"--allow-dll"});
    expect("cli: updates",
        in(s, "\"previous\":\"1.0\"") && list_ids() == "Crane 1.1;" && in(f.body("mods/Crane/config.ini"), "500"));
    expect("cli: carries the player's changes over an update, and only those",
        in(s, "\"kept_settings\":[\"speed.travel\"]") && f.body("config/Crane.ini") == "[speed]\ntravel = 900\n");
    expect("cli: keeps the old version", f.there("state/trash/Crane-1.0/mod.ini"));
    f.cli({L"install", b}), f.cli({L"install", b});
    expect(
        "cli: keeps only one old version", f.left_in("state/trash") == 1 && f.there("state/trash/Crane-1.1/Crane.dll"));

    // unpacked by hand, so nobody knows what was shipped: the time of the file tells
    std::error_code ec;
    write(f.root / "mods/Hand/mod.ini", "[mod]\nversion = 1\n"), write(f.root / "mods/Hand/main.lua", "x"),
        write(f.root / "mods/Hand/config.ini", "[a]\nb = 7\n");
    auto hand = f.archive(L"Hand-2.zip",
        zip({{"mod.ini", "[mod]\nid = Hand\nversion = 2\n"}, {"main.lua", "x"}, {"config.ini", "[a]\nb = 1\n"}}));
    fs::last_write_time(
        f.root / "mods/Hand/config.ini", fs::last_write_time(f.root / "mods/Hand/mod.ini") + std::chrono::hours(1), ec);
    f.cli({L"install", hand});
    expect("cli: finds changes in a mod that was unpacked by hand",
        in(f.body("config/Hand.ini"), "b = 7") && in(f.body("mods/Hand/config.ini"), "b = 1"));

    f.cli({L"install",
        f.archive(L"Paint-12-1-0-1700000000.zip", zip({{"mod.ini", "[mod]\nversion = 1.0\n"}, {"main.lua", "x"}}))});
    f.cli({L"install", f.archive(L"some name.zip", zip({{"Deep/er/Sky.dll", KEEL_DLL}, {"Deep/er/help.txt", ""}}))});
    expect("cli: the id comes from mod.ini, the DLL or the archive",
        f.there("mods/Paint/main.lua") && f.there("mods/Sky/Sky.dll") && f.there("mods/Hand/main.lua"));

    auto two = f.archive(L"two.zip", zip({{"keel/mods/A1/main.lua", "x"}, {"keel/mods/B1/main.lua", "x"}}));
    auto r = f.cli({L"install", two, L"--json"});
    expect("cli: several mods are refused without --yes", r.code == 1 && in(r.out, "\"ok\":false") &&
                                                              in(r.out, "\"mods\":[\"A1\",\"B1\"]") && !f.asked &&
                                                              !f.there("mods/A1"));
    expect("cli: several mods, the player says no",
        f.cli({L"install", two}).code == 1 && f.asked == 1 && !f.there("mods/A1"));
    expect("cli: several mods with --yes",
        f.cli({L"install", two, L"--yes"}).code == 0 && f.there("mods/A1/main.lua") && f.there("mods/B1/main.lua"));
    auto half = f.archive(L"half.zip", zip({{"keel/mods/C1/main.lua", "x"}, {"keel/mods/D1/D1.dll", "MZ no"}}));
    expect("cli: one bad mod among several stops all",
        f.cli({L"install", half, L"--yes"}).code == 1 && !f.there("mods/C1"));

    // a tool has to ask its person before a DLL goes in; what counts is what was unpacked, not what a list says
    auto code = f.archive(L"code.zip",
        zip({{"keel/mods/E1/main.lua", "x"}, {"keel/mods/F1/F1.dll", KEEL_DLL},
            {"keel/mods/F1/mod.ini", "[mod]\nname = Eff\nversion = 1.2\n"}, {"keel/mods/F1/lib/Helper.DLL", "x"}}));
    r = f.cli({L"install", code, L"--yes", L"--json"});
    expect("cli: a tool is told about DLLs before anything is installed",
        r.code == 1 && in(r.out, "\"ok\":false") &&
            in(r.out, "\"needs_consent\":true,\"programs\":[{\"id\":\"F1\",\"name\":\"Eff\",\"version\":\"1.2\","
                      "\"files\":[") &&
            in(r.out, "\"F1.dll\"") && in(r.out, "lib\\\\Helper.DLL") && !in(r.out, "\"mods\"") &&
            !f.there("mods/E1") && !f.there("mods/F1") && f.left_in("state/staging") == 0);
    expect("cli: and installs them with --allow-dll",
        f.cli({L"install", code, L"--yes", L"--allow-dll", L"--json"}).code == 0 && f.there("mods/E1/main.lua") &&
            f.there("mods/F1/F1.dll"));
    auto names = zip({{"Sly/main.lua", "x"}, {"Sly/Sly.dll", KEEL_DLL}});
    names.replace(names.rfind("Sly/Sly.dll"), 11, "Sly/Sly.txt"); // only in the list at the end
    expect("cli: a list that hides the DLL does not help",
        in(f.json({L"install", f.archive(L"sly.zip", names)}), "\"needs_consent\":true") && !f.there("mods/Sly"));
    f.asked = 0;
    s = f.says({L"install", f.archive(L"G1.zip", zip({{"G1/G1.dll", KEEL_DLL}}))});
    expect("cli: a person gets a note and no question", in(s, "0 ") && in(s, "full access to your PC") && !f.asked);

    // a folder
    auto src = f.top.dir / "work/Mine";
    write(src / "mod.ini", "[mod]\nversion = 1\n"), write(src / "Mine.dll", KEEL_DLL), write(src / "Mine.cpp", "x"),
        write(src / ".git/config", "x"), write(src / "build/a.obj", "x");
    expect("cli: installs a folder, without its sources",
        f.cli({L"install", src.wstring()}).code == 0 && f.there("mods/Mine/Mine.dll") &&
            !f.there("mods/Mine/Mine.cpp") && !f.there("mods/Mine/.git") && !f.there("mods/Mine/build") &&
            fs::exists(src / "Mine.cpp"));
    // .obj is a 3D model or what the compiler left
    write(src / "model/x.obj", "# a model\nv 0 0 0\n"), write(src / "top.obj", "v 0 0 0\n");
    write(src / "Mine.obj", std::string("\x64\x86\x05\0", 4)),
        write(src / "model/b.obj", std::string("\0\0\xFF\xFF", 4));
    s = f.json({L"install", src.wstring(), L"--allow-dll"});
    expect("cli: installing a folder keeps models and names what it leaves out",
        f.body("mods/Mine/model/x.obj") == "# a model\nv 0 0 0\n" && f.there("mods/Mine/top.obj") &&
            !f.there("mods/Mine/Mine.obj") && !f.there("mods/Mine/model/b.obj") && in(s, "\"left_out\":[") &&
            in(s, "\"Mine.cpp\"") && in(s, "\"Mine.obj\"") && !in(s, "x.obj"));
    expect("cli: will not install from its own mods folder",
        f.cli({L"install", (f.root / "mods/Mine").wstring()}).code == 1 && f.there("mods/Mine/Mine.dll"));

    // mods for DML and UE4SS's LogicMods, as their pages have them
    auto logic = f.archive(
        L"DevMenu-21-1-2-1700000000.zip", zip({{"LogicMods/DevMenu_P.pak", "pak"}, {"LogicMods/DevMenu_P.utoc", "toc"},
                                              {"LogicMods/DevMenu_P.ucas", "cas"}, {"readme.txt", "x"}}));
    s = f.json({L"install", logic});
    expect("cli: a Blueprint mod for other loaders becomes a mod",
        in(s, "\"id\":\"DevMenu\"") && f.body("mods/DevMenu/paks/DevMenu_P.pak") == "pak" &&
            f.there("mods/DevMenu/paks/DevMenu_P.utoc") && f.there("mods/DevMenu/paks/DevMenu_P.ucas") &&
            in(f.body("mods/DevMenu/mod.ini"), "name = DevMenu") && !in(s, "LogicMods as well"));
    write(f.root.parent_path().parent_path().parent_path() / "Content/Paks/LogicMods/DevMenu_P.pak", "pak");
    s = f.json({L"install", logic});
    expect("cli: and says when it is installed twice", in(s, "LogicMods as well") && in(s, "\"previous\":\"unknown\""));

    // a file in use: nothing may change
    HANDLE h = CreateFileW(
        (f.root / "mods/Crane/Crane.dll").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    s = f.says({L"install", a});
    CloseHandle(h);
    expect("cli: a file in use leaves the old version in place",
        in(s, "1 The installed version could not be replaced") && in(f.body("mods/Crane/mod.ini"), "1.1") &&
            f.there("mods/Crane/Crane.dll") && f.there("state/trash/Crane-1.1/Crane.dll") &&
            f.left_in("state/staging") == 0);

    s = f.says({L"install", f.archive(L"needy.zip", zip({{"Needy/mod.ini", "[mod]\nrequires = Zed >= 2\nkeel = 0.1\n"},
                                                        {"Needy/main.lua", "x"}}))});
    expect("cli: says when a mod cannot run yet", in(s, "0 ") && in(s, "needs Zed >= 2.0.0, which is not installed"));
    expect("cli: says that a version is older", in(f.says({L"install", a}), "older than the version you had, 1.1"));
}
void test_bad_archives() {
    Fake f;
    write(f.top.dir / "secret.txt", "x");
    auto refuse = [&](const char* what, const std::string& body, std::string_view why,
                      const wchar_t* name = L"bad.zip") {
        auto before = tree(f.top.dir).size();
        auto s = f.says({L"install", f.archive(name, body)});
        std::error_code ec;
        fs::remove(f.top.dir / name, ec);
        bool ok = s.starts_with("1 ") && in(s, why) && f.left_in("mods") == 0 && f.left_in("state/staging") == 0;
        // state and staging may have been made, nothing else anywhere
        ok &= tree(f.top.dir).size() <= before + 2;
        if (!ok) printf("       %s", s.c_str());
        expect(what, ok);
    };
    const Packed_file fine{"Bad/main.lua", "x"};
    refuse("cli: refuses ..", zip({fine, {"Bad/../../../evil.txt", "x"}}), "leads out of its folder");
    refuse(
        "cli: refuses .. with backslashes", zip({fine, {"Bad\\..\\..\\..\\evil.txt", "x"}}), "leads out of its folder");
    refuse("cli: refuses an absolute path", zip({fine, {"/evil.txt", "x"}}), "absolute path");
    refuse("cli: refuses a drive letter", zip({fine, {"C:/evil.txt", "x"}}), "drive letter");
    refuse("cli: refuses a hidden stream", zip({fine, {"Bad/main.lua:evil", "x"}}), "colon");
    refuse("cli: refuses device names", zip({fine, {"Bad/nul.txt", "x"}}), "does not allow");
    refuse("cli: refuses control characters", zip({fine, {"Bad/a\nb", "x"}}), "does not allow");
    refuse("cli: refuses a link in a zip", zip({fine, {"Bad/link", "..\\..\\secret.txt", 0120777}}),
        "a link or another special file");
    refuse("cli: refuses a symbolic link in a tar", tar_with("Bad/link", '2', "../../secret.txt"),
        "a link or another special file", L"bad.tar");
    refuse("cli: refuses a hard link in a tar", tar_with("Bad/link", '1', "../../secret.txt"),
        "a link or another special file", L"bad.tar");
    refuse(
        "cli: refuses a device in a tar", tar_with("Bad/dev", '3', ""), "a link or another special file", L"bad.tar");
    refuse("cli: refuses a list with invented lines", tar_with("Bad/x", '0', "", "me\n-rw-r--r-- 0"), "confusing",
        L"bad.tar");
    refuse("cli: refuses a file that lies about its size", zip({fine, {"Bad/big", std::string(300000, 'x'), 0, 10}}),
        "cannot be read");
    refuse("cli: refuses what is no archive", "#mtree\nBad/x type=file contents=C:/Windows/win.ini\n",
        "not a zip, 7z, rar or tar");
    refuse("cli: refuses a damaged archive", zip({fine, {"Bad/x", "y"}}).substr(0, 60), "cannot be read");
    refuse("cli: refuses an empty archive", std::string("PK\5\6", 4) + std::string(18, 0), "not a zip");
    refuse("cli: refuses an archive without a mod", zip({{"Stuff/readme.txt", "x"}}), "no Keel mod");
    refuse("cli: explains DML", zip({{"dml/dml_P.pak", "x"}, {"dml/dml_P.ucas", "x"}}), "This is DML itself");
    refuse("cli: paks to choose from", zip({{"Red/A_P.pak", "x"}, {"Blue/A_P.pak", "x"}}), "the folder you want");
    refuse("cli: explains a UE4SS mod", zip({{"Cool/Scripts/main.lua", "x"}, {"Cool/enabled.txt", ""}}), "UE4SS");
    refuse("cli: explains Keel itself", zip({{"dsound.dll", "x"}, {"keel/keel.dll", "x"}}), "Keel itself");
    refuse("cli: refuses a 32-bit DLL", zip({{"Bad/Bad.dll", dll({"keel_mod_api"}, false)}}), "64-bit");
    refuse("cli: refuses a DLL of something else", zip({{"Bad/Bad.dll", dll({"start_mod"})}}), "not a Keel mod");
    refuse("cli: refuses an id that is a path",
        zip({{"Bad/main.lua", "x"}, {"Bad/mod.ini", "[mod]\nid = ..\\..\\evil\n"}}), "cannot be the id");
    refuse("cli: refuses an id with a comma", zip({{"Cool, mod/main.lua", "x"}}), "cannot be the id", L"bad.zip");
    refuse("cli: refuses an id that is not its folder",
        zip({{"keel/mods/Bad/main.lua", "x"}, {"keel/mods/Bad/mod.ini", "[mod]\nid = Good\n"}}), "They must be equal");
    refuse("cli: refuses compiled Lua", zip({{"Bad/main.lua", "\x1bLua\x54"}}), "compiled");
    refuse("cli: explains letters tar.exe cannot read", zip({fine, {"Bad/\xD0\x9A\xE6\x97\xA5.txt", "x"}}),
        "Unpack it by hand");
    refuse("cli: refuses the same mod twice",
        zip({{"Bad/main.lua", "x"}, {"Other/main.lua", "x"}, {"Other/mod.ini", "[mod]\nid = bad\n"}}), "twice");

    std::vector<Packed_file> many{fine};
    for (int i = 0; i < 40; ++i) many.push_back({"Bad/" + std::to_string(i), "xxxxxxxxxx"});
    auto a = f.archive(L"many.zip", zip(many));
    auto limited = [&](Limits l) {
        try {
            unpack(a, f.top.dir / "out", l);
            return std::string("unpacked");
        } catch (const Error& e) { return std::string(e.what()); }
    };
    expect("cli: refuses too many files",
        in(limited({30, 1 << 20}), "unpacks to more") && !fs::exists(f.top.dir / "out/Bad"));
    auto big = f.archive(L"many.zip", zip({{"Bad/a", std::string(3000, 'x')}, {"Bad/b", std::string(3000, 'x')}}));
    expect("cli: refuses too much", in(limited({30, 4000}), "larger than") && in(limited({30, 100}), "larger than"));
    expect("cli: within the limits it unpacks",
        limited({30, 1 << 20}) == "unpacked" && fs::exists(f.top.dir / "out/Bad/a"));
}
void test_mods() {
    Fake f;
    write(f.root / "mods/Base/mod.ini", "[mod]\nname = The base\nversion = 1.5\nauthor = \"Me\"\ngame = 0.12\n"),
        write(f.root / "mods/Base/main.lua", "x");
    write(f.root / "mods/Top/mod.ini", "[mod]\nrequires = Base >= 1.2\n"), write(f.root / "mods/Top/Top.dll", KEEL_DLL);
    write(f.root / "mods/Lost/mod.ini", "[mod]\nrequires = Zed\n"), write(f.root / "mods/Lost/content/a.ini", "x");
    make_folder(f.root / "mods/not a mod");
    auto s = f.json({L"list"});
    expect(
        "cli: list", in(s, "\"running\":false") &&
                         in(s, "\"id\":\"Base\",\"name\":\"The base\",\"version\":\"1.5\",\"author\":\"\\\"Me\\\"\"") &&
                         in(s, "\"needed_by\":[\"Top\"]") && in(s, "\"requires\":[\"Base >= 1.2.0\"]") &&
                         in(s, "\"code\":false,\"script\":true") &&
                         in(s, "\"problem\":\"needs Zed, which is not installed\"") && !in(s, "not a mod"));
    expect("cli: disable", f.cli({L"disable", L"base"}).code == 0 && f.body("state/disabled.ini") == "Base = by you\n");
    s = f.json({L"list"});
    expect("cli: a mod whose base is off does not run",
        in(s, "needs The base, which is off") && in(s, "\"enabled\":false,\"state\":\"off\""));
    write(f.root / "state/disabled.ini", "Base = by you\nTop = by you\nLost = the game died while running it (tick)\n");
    s = f.says({L"enable", L"Top"});
    expect("cli: enabling takes along what the mod needs",
        in(s, "0 Top is on, and Base with it") &&
            f.body("state/disabled.ini") == "Lost = the game died while running it (tick)\n");
    write(f.root / "mods/Esc/main.lua", "x"), write(f.root / "mods/Esc/mod.ini", "[mod]\nname = \x1b[2Jbad\n");
    expect("cli: a mod's name cannot drive the terminal",
        in(f.says({L"list"}), "[2Jbad") && !in(f.says({L"list"}), "\x1b") && in(f.json({L"list"}), "\\u001b[2Jbad"));
    f.cli({L"remove", L"Esc"});
    expect("cli: a mod switched off after a crash says so", in(f.json({L"list"}), "the game died while running it"));
    expect("cli: a mod that is not there",
        in(f.says({L"enable", L"Nope"}), "1 There is no mod called Nope. Installed: ") &&
            in(f.json({L"remove", L"Nope"}), "{\"ok\":false,\"error\":\"There is no"));

    write(f.root / "mods/Base/settings.ini",
        "[speed.travel]\ntype = number\ndefault = 600\nmin = 100\nmax = 2000\nstep = 50\nname = Speed\n[view]\ntype = "
        "choice\nchoices = cab, outside\ndefault = cab\n");
    write(f.root / "mods/Base/config.ini", "[speed]\ntravel = 700\n");
    s = f.json({L"settings", L"Base"});
    expect("cli: settings",
        in(s,
            "\"key\":\"speed.travel\",\"type\":\"number\",\"value\":\"700\",\"default\":\"700\",\"name\":\"Speed\"") &&
            in(s, "\"min\":100,\"max\":2000,\"step\":50") && in(s, "\"choices\":[\"cab\",\"outside\"]"));
    s = f.json({L"settings", L"Base", L"speed.travel", L"913"});
    expect("cli: a setting is brought into shape and saved", in(s, "\"value\":\"900\"") &&
                                                                 in(f.body("config/Base.ini"), "travel = 900") &&
                                                                 in(f.body("mods/Base/config.ini"), "700"));
    f.cli({L"settings", L"Base", L"speed.travel", L"700"});
    expect("cli: the default is not stored as the player's own choice", !in(f.body("config/Base.ini"), "travel"));
    // as Keel Manager calls it: options first, then the words, and a value that looks like an option
    write(f.root / "mods/Lost/settings.ini", "[a.b]\ntype = text\ndefault = x\n");
    auto set = command_line(
        {L"--json", L"--game", f.folder.wstring(), L"settings", L"Lost", L"--", L"a.b", L"--json"}, World{{}, f.home});
    expect("cli: a value behind --",
        set.code == 0 && set.out.starts_with("{\"ok\":true") && f.body("config/Lost.ini") == "[a]\nb = --json\n");
    expect("cli: a value that makes no sense", in(f.says({L"settings", L"Base", L"view", L"roof"}),
                                                   "1 'roof' does not work for view. It needs one of cab, outside."));
    f.cli({L"settings", L"Base", L"view", L"OUTSIDE"});
    expect("cli: back to the default",
        in(f.says({L"settings", L"Base", L"speed.travel", L"--default"}), "0 speed.travel = 700") &&
            f.body("config/Base.ini") == "view = outside\n");

    make_folder(f.root / "state/trash/Base-0.9"), make_folder(f.root / "state/trash/Base-Two-0.9");
    s = f.json({L"remove", L"The base"});
    expect("cli: remove", in(s, "\"ok\":true") && in(s, "Top needs it") && !f.there("mods/Base") &&
                              f.there("state/trash/Base-1.5/main.lua") && f.there("config/Base.ini"));
    expect("cli: remove clears only its own old versions",
        !f.there("state/trash/Base-0.9") && f.there("state/trash/Base-Two-0.9"));

    // somebody's work folder, linked into the game
    auto work = f.top.dir / "work";
    write(work / "main.lua", "x");
    junction(f.root / "mods/Dev", work);
    expect("cli: will not replace a linked mod",
        is_link(f.root / "mods/Dev") &&
            in(f.says({L"install", f.archive(L"Dev.zip", zip({{"Dev/main.lua", "new"}}))}), "is a link"));
    expect("cli: removes only the link to a work folder",
        f.cli({L"remove", L"Dev"}).code == 0 && !f.there("mods/Dev") && fs::exists(work / "main.lua"));
    make_folder(f.top.dir / "tree");
    junction(f.top.dir / "tree/l", work);
    bool linked = is_link(f.top.dir / "tree/l");
    remove_tree(f.top.dir / "tree");
    expect("cli: deleting never goes through a link",
        linked && !fs::exists(f.top.dir / "tree") && fs::exists(work / "main.lua"));
}
void test_profiles() {
    Fake f;
    for (auto id : {"A", "B", "C"})
        write(f.root / "mods" / id / "main.lua", "x"),
            write(f.root / "mods" / id / "mod.ini",
                std::string("[mod]\nversion = 1.0\nhomepage = https://example.com/") + id + "\n");
    f.cli({L"profile", L"save", L"All"});
    f.cli({L"disable", L"B"});
    f.cli({L"profile", L"save", L"Less"});
    auto s = f.json({L"profile"});
    expect("cli: profiles", in(s, "\"active\":\"Less\"") && in(s, "{\"name\":\"All\",\"mods\":[\"A\",\"B\",\"C\"]}") &&
                                in(s, "{\"name\":\"Less\",\"mods\":[\"A\",\"C\"]}"));
    expect("cli: use a profile",
        in(f.json({L"profile", L"use", L"all"}), "\"active\":\"All\"") && f.body("state/disabled.ini").empty());
    f.cli({L"profile", L"use", L"Less"});
    expect("cli: using a profile switches the others off", f.body("state/disabled.ini") == "B = by you\n");
    auto file = (f.top.dir / "mine.ini").wstring();
    expect("cli: export", f.cli({L"profile", L"export", file}).code == 0 && in(util::read_file(file), "mods = A, C") &&
                              in(util::read_file(file), "https://example.com/A"));
    expect("cli: export does not replace a file unasked", f.cli({L"profile", L"export", file}).code == 1);
    f.cli({L"remove", L"C"});
    s = f.json({L"profile", L"import", file});
    expect("cli: import tells what is missing and replaces nothing",
        in(s, "\"name\":\"Less 2\"") && in(s, "C 1.0 is not installed. Its page: https://example.com/C") &&
            f.there("profiles/Less.ini"));
    expect("cli: a profile's name cannot be a path",
        f.cli({L"profile", L"save", L"..\\evil"}).code == 1 && !f.there("evil.ini"));
    expect("cli: importing something else", f.cli({L"profile", L"import", f.archive(L"x.txt", "hello")}).code == 1);
    expect("cli: delete a profile", f.cli({L"profile", L"delete", L"All"}).code == 0 && !f.there("profiles/All.ini") &&
                                        f.cli({L"profile", L"delete", L"All"}).code == 1);
}
void test_saves() {
    Fake f;
    auto live = f.home / "Saved/SaveGames";
    expect("cli: no saves to back up", f.cli({L"saves", L"backup"}).code == 1);
    write(live / "Slot1.sav", "old"), write(live / "deep/meta.sav", "m");
    auto s = f.json({L"saves", L"backup"});
    expect("cli: backup by hand", in(s, "\"kind\":\"by-hand\"") && in(s, "\"files\":2") && in(s, "\"size\":4"));
    auto name = backups(Game::at(f.folder)).at(0).name;
    write(f.root / "state/saves/Saved/2020-01-02_03-04-05/a.sav", "a"),
        write(f.root / "state/saves/Saved_Test/2021-01-02_03-04-05_before-mods-changed/a.sav", "a");
    write(f.root / "state/saves/Saved/2020-01-02_03-04-06.part/a.sav", "a"),
        write(f.root / "state/saves/Saved/mods.txt", "A\n");
    s = f.json({L"saves"});
    expect("cli: list of backups", in(s, "{\"name\":\"2020-01-02_03-04-05\",\"time\":\"2020-01-02T03:04:05\",\"size\":"
                                         "1,\"files\":1,\"kind\":\"auto\"}") &&
                                       in(s, "\"name\":\"Saved_Test/2021-01-02_03-04-05_before-mods-changed\"") &&
                                       in(s, "\"kind\":\"before-mods-changed\"") && !in(s, ".part"));
    write(live / "Slot1.sav", "newer"), write(live / "Slot2.sav", "x");
    auto w = util::widen(name);
    expect("cli: restoring asks first",
        f.cli({L"saves", L"restore", w}).code == 1 && f.asked == 1 && util::read_file(live / "Slot1.sav") == "newer");
    {
        Running game(f);
        expect("cli: restoring is refused while the game runs",
            in(f.says({L"saves", L"restore", w, L"--yes"}), "Close the game first") &&
                util::read_file(live / "Slot1.sav") == "newer");
    }
    f.yes = true;
    s = f.says({L"saves", L"restore", w});
    expect("cli: restore", s.starts_with("0 ") && util::read_file(live / "Slot1.sav") == "old" &&
                               !fs::exists(live / "Slot2.sav") && fs::exists(live / "deep/meta.sav") &&
                               children(live.parent_path(), true).size() == 1);
    bool kept = false;
    for (auto& b : backups(Game::at(f.folder)))
        kept |= b.kind == "by-hand" && util::read_file(b.folder / "Slot1.sav") == "newer" &&
                util::read_file(b.folder / "Slot2.sav") == "x";
    expect("cli: restoring keeps what was there", kept);
    HANDLE h =
        CreateFileW((live / "Slot1.sav").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    s = f.says({L"saves", L"restore", L"2020-01-02_03-04-05"});
    CloseHandle(h);
    expect("cli: saves in use are left alone", in(s, "in use by another program") &&
                                                   util::read_file(live / "Slot1.sav") == "old" &&
                                                   children(live.parent_path(), true).size() == 1);
    {
        std::optional<Lock> busy;
        busy.emplace(f.root); // the restore gets as far as this, and meanwhile the game starts
        std::thread later([&] { s = f.says({L"saves", L"restore", L"2020-01-02_03-04-05"}); });
        Sleep(500);
        Running game(f);
        busy.reset();
        later.join();
    }
    expect("cli: a game that starts during a restore stops it", in(s, "1 Close the game first") &&
                                                                    util::read_file(live / "Slot1.sav") == "old" &&
                                                                    children(live.parent_path(), true).size() == 1);
    write(live.parent_path() / "SaveGames.keel-old/Slot1.sav", "the only one");
    s = f.says({L"saves", L"restore", L"2020-01-02_03-04-05"});
    bool found = false;
    for (auto& d : children(live.parent_path(), true)) found |= util::read_file(d / "Slot1.sav") == "the only one";
    expect("cli: restoring never deletes saves an earlier restore left behind",
        s.starts_with("0 ") && found && util::read_file(live / "a.sav") == "a");
    auto other = f.top.dir / "OtherDisk";
    write(other / "Slot1.sav", "linked");
    remove_tree(live), junction(live, other);
    s = f.says({L"saves", L"restore", L"2020-01-02_03-04-05"});
    expect("cli: linked saves are left alone",
        in(s, "1 ") && in(s, "is a link") && is_link(live) && util::read_file(other / "Slot1.sav") == "linked");
    RemoveDirectoryW(live.c_str());
    expect("cli: restoring something that is not there", f.cli({L"saves", L"restore", L"..\\..\\x"}).code == 1);
}
void test_running_game() {
    Fake f;
    write(f.root / "mods/A/main.lua", "x"), write(f.root / "mods/P/paks/P.pak", "x"),
        write(f.root / "mods/P/paks/P.utoc", "x"), write(f.root / "mods/P/paks/P.ucas", "x");
    Running game(f);
    auto pid = std::to_string(game.pi.dwProcessId);
    write(f.root / "state/status.ini",
        "[keel]\nversion = 0.9.0\nbuild = 0.12.0.1\nphase = running\nsafe_mode = false\npid = " + pid +
            "\n[mod.A]\nstate = running\nproblem =\n[mod.P]\nstate = restart\nproblem = later\n");
    auto s = f.json({L"list"});
    expect("cli: list of a running game", in(s, "\"running\":true,\"build\":\"0.12.0.1\"") &&
                                              in(s, "\"state\":\"running\"") &&
                                              in(s, "\"state\":\"restart\",\"problem\":\"later\""));
    std::string got;
    HANDLE p = CreateNamedPipeW((L"\\\\.\\pipe\\keel-" + util::widen(pid)).c_str(), PIPE_ACCESS_DUPLEX,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE, 1, 65536, 65536, 0, nullptr);
    std::thread loader([&] { // answers as the loader does
        for (int i = 0; i < 3; ++i) {
            if (!ConnectNamedPipe(p, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED) break;
            char b[1000];
            DWORD n = 0;
            ReadFile(p, b, sizeof b, &n, nullptr);
            got += std::string(b, n) + "|";
            std::string a = i == 0 ? "A  off\n" : i == 1 ? "failed: it did not want to\n" : "objects 5\n";
            WriteFile(p, a.c_str(), (DWORD)a.size() + 1, &n, nullptr);
            FlushFileBuffers(p), DisconnectNamedPipe(p);
        }
        CloseHandle(p);
    });
    s = f.says({L"disable", L"a"});
    auto t = f.says({L"enable", L"A"}), u = f.says({L"status", L"two words"});
    loader.join();
    expect("cli: switches through the running game", in(s, "0 A is off.") && !f.there("state/disabled.ini"));
    expect("cli: the running game's refusal is passed on", in(t, "1 A: it did not want to"));
    expect("cli: other commands go to the game",
        u == "0 objects 5\n" && got == "disable \"A\"|enable \"A\"|status \"two words\"|");
    expect("cli: without an answer the choice is saved for the next start",
        in(f.says({L"disable", L"A"}), "0 A is off. Restart the game.") &&
            in(f.body("state/disabled.ini"), "A = by you"));
    expect(
        "cli: pak files in use", in(f.says({L"remove", L"P"}), "Close the game first") && f.there("mods/P/paks/P.pak"));
    expect("cli: Keel does not answer", in(f.says({L"status"}), "Keel is not answering"));
}
void test_doctor() {
    Fake f;
    auto has = [&](const std::string& s, std::string_view name, std::string_view result, std::string_view text) {
        size_t i = s.find("{\"name\":\"" + std::string(name) + "\",\"result\":\"" + std::string(result) + "\"");
        return i != s.npos && in(s.substr(i, s.find('}', i) - i), text);
    };
    write(f.root / "mods/Good/main.lua", "x"), write(f.root / "state/status.ini", "[keel]\nphase = running\n");
    auto r = f.cli({L"doctor", L"--json"});
    expect("cli: doctor finds nothing wrong", r.code == 0 && !in(r.out, "\"problem\"") && !in(r.out, "\"warning\""));
    write(f.win64 / "version.dll", "AssetBridge"), write(f.win64 / "dwmapi.dll", "x");
    expect("cli: doctor only mentions other tools",
        f.cli({L"doctor"}).code == 0 && in(f.says({L"doctor"}), "AssetBridge") && in(f.says({L"doctor"}), "UE4SS"));
    write(f.win64 / "version.dll", std::string("k\0e\0e\0l\0\\\0k\0e\0e\0l\0.\0d\0l\0l\0", 26)),
        write(f.win64 / "dsound.dll", "other");
    write(f.root / "mods/Pak/paks/x.pak", "x"), write(f.root / "mods/Lost/main.lua", "x"),
        write(f.root / "mods/Lost/mod.ini", "[mod]\nrequires = Zed\n");
    write(f.root / "mods/Old/Old.dll", dll({}, false)), write(f.root / "mods/Alien/Alien.dll", dll({"start"})),
        write(f.root / "mods/Twice/Twice/mod.ini", "x"), write(f.root / "mods/x.zip", "x");
    write(f.root / "mods/Debug/Debug.dll", dll({"keel_mod_api", "keel_mod_load"}, true, "VCRUNTIME140D.dll")),
        write(f.root / "state/status.ini", "[keel]\nphase = stopped\nproblem = unknown build\n");
    auto links = f.folder / "Voyage/Content/Paks/~keel";
    make_folder(links), make_folder(f.top.dir / "gone");
    junction(links / "Gone", (f.top.dir / "gone"));
    r = f.cli({L"doctor", L"--json"});
    auto& s = r.out;
    expect("cli: doctor, files of Keel", r.code == 1 && has(s, "Old Keel files", "problem", "version.dll") &&
                                             has(s, "Starter", "problem", "not the one from Keel"));
    expect("cli: doctor, mods", has(s, "Mod Pak", "warning", ".utoc") && has(s, "Mod Lost", "problem", "needs Zed") &&
                                    has(s, "Mod Old", "problem", "64-bit") &&
                                    has(s, "Mod Alien", "problem", "not a Keel mod") &&
                                    has(s, "Mod Debug", "warning", "debug build"));
    expect("cli: doctor, things in the wrong place", has(s, "Folder Twice", "problem", "too deep") &&
                                                         has(s, "File x.zip", "warning", "archive") &&
                                                         has(s, "Pak links", "warning", "Gone"));
    expect("cli: doctor, last start", has(s, "Last start", "problem", "unknown build"));
    write(f.root / "state/status.ini", "[keel]\nphase = running\nsafe_mode = true\n");
    expect("cli: doctor, safe mode", has(f.json({L"doctor"}), "Last start", "warning", "safe mode"));
    std::error_code ec;
    fs::remove(f.root / "keel.dll", ec);
    expect("cli: doctor, no Keel", has(f.json({L"doctor"}), "Keel", "problem", "missing"));
    RemoveDirectoryW((links / "Gone").c_str());
}
void test_report() {
    std::vector<Secret> who{{L"Пётр", L"<user>"}, {L"ann", L"<user>"}, {L"DESK-1", L"<pc>"}};
    auto hide = [&](const char* s) { return redact(s, who); };
    expect("cli: names are hidden", hide("C:\\Users\\Ann\\x ANN annex_ann, DESK-1! ПЁТР") ==
                                        "C:\\Users\\<user>\\x <user> annex_<user>, <pc>! <user>");
    expect("cli: any folder under Users is hidden",
        hide("c:/users/John Doe/a D:\\\\Users\\\\JOHNDO~1\\\\b C:\\Users\\Bob now") ==
            "c:/users/<user>/a D:\\\\Users\\\\<user>\\\\b C:\\Users\\<user> now");
    expect("cli: Steam numbers are hidden", hide("id 76561198000000001, x76561198000000001_ 765611980000000012 17") ==
                                                "id <steam-id>, x<steam-id>_ 765611980000000012 17");
    Fake f;
    auto me = secrets_of_this_pc();
    expect("cli: knows whom to hide", me.size() >= 2);
    std::string mine;
    for (auto& x : me) mine += " " + util::narrow(x.text) + " C:\\Users\\" + util::narrow(x.text) + "\\a";
    write(f.root / "keel.log", "hello" + mine + " 76561198000000001"), write(f.root / "keel.log.prev", "before"),
        write(f.root / "mods/A/main.lua", "x");
    write(f.root / "mods/A/76561198000000001.txt", "x"), write(f.root / "state/disabled.ini", "A = by you\n");
    auto out = f.top.dir / "r.zip";
    auto s = f.json({L"report", out.wstring()});
    unpack(out, f.top.dir / "seen");
    std::string all;
    for (auto& e : tree(f.top.dir / "seen"))
        if (!e.dir) all += text(e.rel) + "\n" + util::read_file(e.path) + "\n";
    bool clean = !in(all, "76561198000000001");
    clean &= redact(all, me) == all;
    expect("cli: report", in(s, "\"ok\":true,\"file\":\"") && in(all, "keel.log\n") &&
                              in(all, "keel.log.prev\nbefore") && in(all, "doctor.txt\n") && in(all, "mods.txt\n") &&
                              in(all, "disabled.ini\nA = by you") && in(all, "main.lua  1"));
    expect("cli: the report is clean", clean && in(all, "hello <"));
    auto log_of = [&](const wchar_t* name) {
        auto r = f.json({L"report", (f.top.dir / name).wstring()});
        auto seen = f.top.dir / (std::wstring(L"seen ") + name);
        unpack(f.top.dir / name, seen);
        return r + util::read_file(seen / "keel.log");
    };
    write(f.root / "keel.log", "live");
    FILE* log = _wfsopen((f.root / "keel.log").c_str(), L"ab", _SH_DENYWR); // as the running loader holds it
    s = log_of(L"live.zip");
    fclose(log);
    expect("cli: a report made while the game runs has the log", in(s, "\"warnings\":[]}") && s.ends_with("live"));
    HANDLE h = CreateFileW((f.root / "keel.log").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    s = log_of(L"held.zip");
    CloseHandle(h);
    expect("cli: a log that cannot be read is not left out silently",
        in(s, "\"warnings\":[\"keel.log could not be read") && in(s, "This file could not be read"));
    expect("cli: a report does not replace a file unasked", f.cli({L"report", out.wstring(), L"--json"}).code == 1);
}
void test_authors() {
    Fake f;
    auto work = f.top.dir / "work";
    make_folder(work);
    auto make = [&](const wchar_t* name, const wchar_t* kind) {
        return f.cli({L"new", name, kind, L"--in", work.wstring()}).code;
    };
    expect("cli: new", make(L"Lua1", L"--lua") == 0 && make(L"Things", L"--content") == 0 &&
                           f.cli({L"new", L"Cpp1", L"--in", work.wstring()}).code == 0);
    expect("cli: new never overwrites", make(L"Lua1", L"--lua") == 1);
    expect("cli: new refuses bad names",
        make(L"1st", L"--lua") == 1 && make(L"..\\x", L"--lua") == 1 && make(L"a b", L"--lua") == 1);
    expect("cli: what new makes passes the check",
        in(f.says({L"check", (work / "Lua1").wstring()}), "0 Lua1 looks fine") &&
            in(f.says({L"check", (work / "Things").wstring()}), "0 Things looks fine"));
    expect("cli: source without a build", in(f.says({L"check", (work / "Cpp1").wstring()}), "Build it first"));
    write(work / "Cpp1/build/mods/Cpp1/Cpp1.dll", KEEL_DLL);
    expect("cli: a source folder stands for what its build made",
        in(f.says({L"check", (work / "Cpp1").wstring()}), "0 ") &&
            f.cli({L"install", (work / "Cpp1").wstring()}).code == 0 && f.there("mods/Cpp1/Cpp1.dll"));
    write(work / "Cpp1/Cpp1.dll", KEEL_DLL), write(work / "Cpp1/Cpp1.pdb", "x"), write(work / "Cpp1/.vs/x", "x"),
        write(work / "Cpp1/tests/t.txt", "x"), write(work / "Cpp1/textures/a.png", "x");
    auto out = work / "o.zip";
    auto s = f.json({L"pack", (work / "Cpp1").wstring(), out.wstring()});
    expect("cli: pack", in(s, "\"files\":[\"Cpp1.dll\",\"mod.ini\",\"settings.ini\",\"textures\\\\a.png\"]") &&
                            in(s, "Cpp1.pdb") && in(s, "tests\\\\"));
    expect("cli: what was packed installs", f.cli({L"install", out.wstring()}).code == 0 &&
                                                f.there("mods/Cpp1/textures/a.png") && !f.there("mods/Cpp1/Cpp1.cpp"));
    write(work / "Cpp1/model/lamp.obj", "o lamp\nv 0 0 0\n"), write(work / "Cpp1/Cpp1.obj", std::string("\x64\x86", 2));
    s = f.json({L"pack", (work / "Cpp1").wstring(), out.wstring()});
    expect("cli: pack keeps models",
        in(s, "\"model\\\\lamp.obj\"") && in(s, "\"left_out\":[") && s.find("Cpp1.obj") > s.find("left_out") &&
            s.find("lamp.obj") < s.find("left_out") && f.cli({L"install", out.wstring()}).code == 0 &&
            f.there("mods/Cpp1/model/lamp.obj"));
    unpack(out, work / "seen");
    expect("cli: the archive is laid out from the game folder",
        fs::exists(work / "seen/Voyage/Binaries/Win64/keel/mods/Cpp1/Cpp1.dll"));
    auto seven = work / "o.7z";
    expect("cli: 7z", f.cli({L"pack", (work / "Lua1").wstring(), seven.wstring()}).code == 0 &&
                          f.cli({L"install", seven.wstring()}).code == 0 && f.there("mods/Lua1/main.lua"));
    write(work / "Lua1/settings.ini", "[a]\ntype = nonsense\n"), write(work / "Lua1/src/part.lua", "x");
    s = f.json({L"check", (work / "Lua1").wstring()});
    expect("cli: check names mistakes", in(s, "{\"ok\":false") && in(s, "unknown type 'nonsense'"));
    expect("cli: pack stops at mistakes unless told otherwise",
        f.cli({L"pack", (work / "Lua1").wstring(), out.wstring()}).code == 1 &&
            f.cli({L"pack", (work / "Lua1").wstring(), out.wstring(), L"--yes"}).code == 0);
    expect("cli: a Lua mod keeps its scripts in src",
        f.cli({L"install", (work / "Lua1").wstring()}).code == 0 && f.there("mods/Lua1/src/part.lua"));
    // templates of the SDK, if they lie next to the program
    write(f.top.dir / "tools/sdk/templates/lua/@NAME@.txt", "I am @NAME@");
    make(L"Kit", L"--lua");
    expect("cli: new uses the SDK's templates", util::read_file(work / "Kit/Kit.txt") == "I am Kit");
}
void test_words() {
    Fake f;
    expect("cli: wrong usage is 2", f.cli({L"install"}).code == 2 && f.cli({L"list", L"x"}).code == 2 &&
                                        f.cli({L"saves", L"eat"}).code == 2 &&
                                        command_line({L"list", L"--game"}, {}).code == 2);
    expect("cli: errors as JSON", in(f.json({L"install"}), "{\"ok\":false,\"error\":\"Usage: keelctl install"));
    expect("cli: a folder without the game",
        command_line({L"list", L"--game", f.top.dir.wstring(), L"--json"}, {}).out.starts_with("{\"ok\":false"));
    expect("cli: help and version", in(f.says({}), "0 keelctl - ") &&
                                        in(f.json({L"version"}), "{\"ok\":true,\"keelctl\":\"") &&
                                        command_line({L"version"}, World{}).code == 0);
    expect("cli: a game command without the game",
        in(f.says({L"hooks"}), "1 'hooks' is a command for the running game. The game is not running."));
    {
        Lock one(f.root);
        auto t = GetTickCount64();
        expect("cli: one tool at a time",
            in(f.says({L"disable", L"x"}), "1 There is no mod") &&
                in(f.says({L"install", f.archive(L"a.zip", zip({{"A/main.lua", "x"}}))}), "Another Keel tool") &&
                GetTickCount64() - t < 10000);
    }
    expect("cli: and then the next", f.cli({L"install", (f.top.dir / "a.zip").wstring()}).code == 0);
}
} // namespace

void test_cli(void (*check)(const char*, bool)) {
    expect = check;
    for (auto t : {test_names, test_finding_the_game, test_install, test_bad_archives, test_mods, test_profiles,
             test_saves, test_running_game, test_doctor, test_report, test_authors, test_words})
        try {
            t();
        } catch (const std::exception& e) { check((std::string("cli: unexpected error: ") + e.what()).c_str(), false); }
}
