#include "game.h"
#include "keel/version.h"
#include "util.h"
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>

namespace manager {
static bool has_game(const fs::path& win64) {
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW((win64 / L"*-Win64-Shipping.exe").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    return true;
}
static std::string quoted_after(
    std::string_view s, std::string_view key, size_t& at) { // "key"  :  "value", as in .vdf, .acf and .item files
    at = s.find("\"" + std::string(key) + "\"", at);
    if (at == s.npos) return "";
    at = s.find('"', at + key.size() + 2);
    if (at == s.npos) return "";
    std::string r;
    for (++at; at < s.size() && s[at] != '"'; ++at) r += s[at] == '\\' && at + 1 < s.size() ? s[++at] : s[at];
    return r;
}
std::vector<fs::path> steam_libraries(const fs::path& steam) {
    std::vector<fs::path> r{steam};
    auto s = util::read_file(steam / "steamapps" / "libraryfolders.vdf");
    for (size_t at = 0; at != s.npos;)
        if (auto p = quoted_after(s, "path", at); !p.empty()) r.push_back(util::widen(p));
    return r;
}
static std::wstring registry(HKEY root, const wchar_t* key, const wchar_t* name) {
    wchar_t b[1024];
    DWORD n = sizeof b;
    return RegGetValueW(root, key, name, RRF_RT_REG_SZ, nullptr, b, &n) ? L"" : b;
}
Places Places::of_this_pc() {
    Places p;
    wchar_t b[32768]{};
    GetModuleFileNameW(nullptr, b, (DWORD)std::size(b));
    p.exe_folder = fs::path(b).parent_path();
    for (auto s : {registry(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"),
             registry(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath")})
        if (!s.empty()) p.steam.push_back(fs::path(s).make_preferred());
    if (GetEnvironmentVariableW(L"ProgramData", b, (DWORD)std::size(b)))
        p.epic = fs::path(b) / "Epic" / "EpicGamesLauncher" / "Data" / "Manifests";
    return p;
}

Game Game::at(const fs::path& given) {
    std::error_code ec;
    auto p = fs::absolute(given, ec).lexically_normal().make_preferred();
    if (!p.has_filename()) p = p.parent_path();
    auto inside = fs::path("Voyage") / "Binaries" / "Win64";
    std::vector<fs::path> tries{p / inside, p / "Binaries" / "Win64", p, p.parent_path()};
    for (auto& w : tries)
        if (has_game(w)) {
            Game g;
            g.win64 = w, g.root = w / "keel", g.folder = w.parent_path().parent_path().parent_path(),
            g.store = "manual";
            if (fs::is_directory(g.folder / ".egstore", ec))
                g.store = "epic";
            else if (same(g.folder.parent_path().filename().wstring(), L"common") &&
                     same(g.folder.parent_path().parent_path().filename().wstring(), L"steamapps"))
                g.store = "steam";
            return g;
        }
    throw Error("The Last Caretaker is not in " + text(p) + ". Give the folder called Voyage in steamapps\\common.");
}
Game Game::find(const Places& places, const std::optional<fs::path>& given) {
    if (given) return at(*given);
    std::vector<fs::path> tries;
    if (!places.exe_folder.empty()) tries.push_back(places.exe_folder);
    for (auto& s : places.steam)
        for (auto& lib : steam_libraries(s)) {
            size_t at = 0;
            auto name = quoted_after(util::read_file(lib / "steamapps" / "appmanifest_1783560.acf"), "installdir", at);
            tries.push_back(lib / "steamapps" / "common" / (name.empty() ? L"Voyage" : util::widen(name)));
        }
    std::error_code ec;
    if (!places.epic.empty())
        for (auto& f : children(places.epic, false))
            if (f.extension() == L".item") {
                size_t at = 0;
                auto s = util::read_file(f);
                fs::path dir = util::widen(quoted_after(s, "InstallLocation", at));
                if (!dir.empty() && has_game(dir / "Voyage" / "Binaries" / "Win64")) tries.push_back(dir);
            }
    for (auto& t : tries)
        if (fs::is_directory(t, ec)) try {
                return at(t);
            } catch (const Error&) {}
    throw Error("The Last Caretaker was not found. Add --game and the folder called Voyage, for example --game "
                "\"D:\\Steam\\steamapps\\common\\Voyage\".");
}

std::string file_version(const fs::path& p) {
    DWORD h, n = GetFileVersionInfoSizeW(p.c_str(), &h);
    if (!n) return "";
    std::string b(n, 0);
    VS_FIXEDFILEINFO* v;
    UINT l;
    if (!GetFileVersionInfoW(p.c_str(), 0, n, b.data()) || !VerQueryValueW(b.data(), L"\\", (void**)&v, &l)) return "";
    return std::to_string(HIWORD(v->dwFileVersionMS)) + "." + std::to_string(LOWORD(v->dwFileVersionMS)) + "." +
           std::to_string(HIWORD(v->dwFileVersionLS));
}
std::string Game::keel() const {
    std::error_code ec;
    if (!fs::exists(root / "keel.dll", ec)) return "";
    if (auto v = file_version(root / "keel.dll"); !v.empty()) return v;
    auto said = util::parse_ini(util::read_file(root / "state" / "status.ini"));
    auto i = said.find("keel.version");
    return i == said.end() || i->second.empty() ? "unknown" : i->second;
}
manifest::Version Game::keel_version() const {
    return manifest::parse_version(keel()).value_or(*manifest::parse_version(KEEL_VERSION));
}

struct Process {
    unsigned long id;
    std::wstring name;
    fs::path folder; // empty if Windows does not tell
};
static std::vector<Process> games() {
    std::vector<Process> r;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{sizeof e};
    for (BOOL ok = Process32FirstW(s, &e); ok; ok = Process32NextW(s, &e)) {
        if (!wcsstr(e.szExeFile, L"-Win64-Shipping.exe")) continue;
        Process p{e.th32ProcessID, e.szExeFile, {}};
        if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.id)) {
            wchar_t b[32768];
            DWORD n = (DWORD)std::size(b);
            if (QueryFullProcessImageNameW(h, 0, b, &n)) p.folder = fs::path(b).parent_path();
            CloseHandle(h);
        }
        r.push_back(std::move(p));
    }
    CloseHandle(s);
    return r;
}
unsigned long Game::running() const {
    std::error_code ec;
    for (auto& p : games())
        if (p.folder.empty() ? fs::exists(win64 / p.name, ec) : fs::equivalent(p.folder, win64, ec)) return p.id;
    return 0;
}
bool Game::any_copy_running() const {
    std::error_code ec;
    auto all = games();
    return std::any_of(all.begin(), all.end(),
        [&](auto& p) { return p.name.starts_with(L"Voyage") || fs::exists(win64 / p.name, ec); });
}

Status::Status(const Game& g) : all(util::parse_ini(util::read_file(g.root / "state" / "status.ini"))) {
    auto pid = g.running();
    live = pid && (*this)["keel.pid"] == std::to_string(pid);
}
std::string Status::operator[](const std::string& k) const {
    auto i = all.find(k);
    return i == all.end() ? "" : i->second;
}

Reasons read_disabled(const Game& g) { return util::parse_ini(util::read_file(g.root / "state" / "disabled.ini")); }
void write_disabled(const Game& g, const Reasons& all) {
    std::string s;
    for (auto& [id, why] : all) s += id + " = " + why + "\n";
    make_folder(g.root / "state");
    if (!util::write_file(g.root / "state" / "disabled.ini", s))
        throw Error(
            "The choice could not be saved in " + text(g.root / "state") + ". Is the game folder write-protected?");
}

std::optional<std::string> ask_game(const Game* g, const std::string& line, std::string& why) {
    HANDLE p = INVALID_HANDLE_VALUE;
    bool any = false;
    std::error_code ec;
    for (auto& e : games()) {
        if (g && !e.folder.empty() && !fs::equivalent(e.folder, g->win64, ec)) continue;
        any = true;
        std::wstring n = L"\\\\.\\pipe\\keel-" + std::to_wstring(e.id);
        for (int t = 0; t < 20 && p == INVALID_HANDLE_VALUE; ++t) {
            p = CreateFileW(n.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (p != INVALID_HANDLE_VALUE || GetLastError() == ERROR_FILE_NOT_FOUND) break;
            WaitNamedPipeW(n.c_str(), 250);
        }
        if (p != INVALID_HANDLE_VALUE) break;
    }
    if (p == INVALID_HANDLE_VALUE) {
        why = any ? "The game is running but Keel is not answering. If the game asks about mods in a small window, "
                    "press OK "
                    "there. Otherwise keel\\keel.log says why."
                  : "The game is not running.";
        return {};
    }
    DWORD mode = PIPE_READMODE_MESSAGE, w;
    SetNamedPipeHandleState(p, &mode, nullptr, nullptr);
    if (line.empty() || line.size() > 65536 || !WriteFile(p, line.data(), (DWORD)line.size(), &w, nullptr)) {
        CloseHandle(p);
        why = "The command could not be sent to the game.";
        return {};
    }
    std::string out, b(65536, 0);
    while (out.empty() || out.back()) { // the answer ends with a zero
        DWORD n = 0;
        if (!ReadFile(p, b.data(), (DWORD)b.size(), &n, nullptr) && GetLastError() != ERROR_MORE_DATA) break;
        if (!n) break;
        out.append(b, 0, n);
    }
    CloseHandle(p);
    while (!out.empty() && !out.back()) out.pop_back();
    return out;
}
} // namespace manager
