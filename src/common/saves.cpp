#include "saves.h"
#include "util.h"
#include <windows.h>
#include <algorithm>
#include <filesystem>
#include <map>
#include <sstream>
#include <stdexcept>
#include <shellapi.h>
#include <shlobj.h>
namespace fs = std::filesystem;
namespace saves {
// A save made while a mod is off loses that mod's items, so the one from before must survive. Runs once per session, before a save is loaded.
using Files = std::map<std::string, std::pair<uintmax_t, fs::file_time_type>>;
static Files sav_files(const fs::path& dir) {
    Files r;
    std::error_code ec;
    for (auto& f : fs::recursive_directory_iterator(dir, ec))
        if (f.path().extension() == ".sav")
            r[util::narrow(fs::relative(f.path(), dir, ec).wstring())] = {f.file_size(ec), f.last_write_time(ec)};
    return r;
}
static const char* const PIN = "_before-mods-changed";
static bool ours(const std::string& n) { // 2026-12-23_18-05-59; anything else in there belongs to the player
    const std::string like = "0000-00-00_00-00-00";
    if (n.size() < like.size()) return false;
    for (size_t i = 0; i < like.size(); ++i)
        if (like[i] == '0' ? !isdigit((unsigned char)n[i]) : n[i] != like[i]) return false;
    return n.size() == like.size() || n.substr(like.size()) == PIN;
}
static std::set<std::string> last_mods(const std::wstring& to) {
    std::set<std::string> r;
    std::istringstream in(util::read_file(to + L"\\mods.txt"));
    for (std::string l; std::getline(in, l);)
        if (auto n = std::string(util::trim(l)); !n.empty()) r.insert(n);
    return r;
}
bool had_mods(const std::wstring& to) { return !last_mods(to).empty(); }
void set_mods(const std::wstring& to, const std::set<std::string>& mods) {
    if (last_mods(to) == mods) return;
    std::string s;
    for (auto& m : mods) s += m + "\n";
    util::write_file(to + L"\\mods.txt", s);
}
std::string set_apart(const std::wstring& to, const std::wstring& name) {
    auto n = util::narrow(name);
    if (n.ends_with(PIN)) return n;
    std::error_code ec;
    fs::rename(fs::path(to) / name, fs::path(to) / (n + PIN), ec);
    return ec ? n : n + PIN;
}
Copy backup(const std::wstring& from_, const std::wstring& to_, const std::set<std::string>& mods,
    const std::string& stamp, int count) {
    fs::path from = from_, to = to_;
    std::error_code ec;
    auto now = sav_files(from);
    if (now.empty()) return {};
    fs::create_directories(to, ec);
    std::vector<fs::path> old, pinned;
    auto look = [&] {
        old.clear(), pinned.clear();
        for (auto& d : fs::directory_iterator(to, ec))
            if (auto n = util::narrow(d.path().filename().wstring()); d.is_directory(ec) && ours(n))
                (n.ends_with(PIN) ? pinned : old).push_back(d.path());
        std::sort(old.begin(), old.end());
        std::sort(pinned.begin(), pinned.end());
    };
    look();
    Copy r;
    for (auto& v : {pinned, old})
        for (auto& d : v)
            if (sav_files(d) == now) r.name = util::narrow(d.filename().wstring());
    if (r.name.empty()) {
        fs::path part = to / (stamp + ".part");
        fs::remove_all(part, ec);
        fs::copy(from, part, fs::copy_options::recursive, ec);
        if (!ec && sav_files(part) != now) ec = std::make_error_code(std::errc::io_error);
        if (!ec) fs::rename(part, to / stamp, ec);
        if (ec) {
            std::error_code e2;
            fs::remove_all(part, e2);
            throw std::runtime_error("the saves could not be backed up: " + ec.message());
        }
        r = {stamp, true};
    }
    for (auto& m : last_mods(to_)) // one of them will not run now: what it added is lost with the next save
        if (!mods.count(m) && !r.name.ends_with(PIN)) r = {set_apart(to_, util::widen(r.name)), true};
    look();
    for (auto v : {&old, &pinned})
        for (size_t i = 0; i + count < v->size(); ++i)
            if (util::narrow((*v)[i].filename().wstring()) != r.name) fs::remove_all((*v)[i], ec);
    return r;
}

std::wstring profile(const wchar_t* command_line) { // -saveddirsuffix=X makes the game use Saved_X
    const std::wstring key = L"-saveddirsuffix=";
    std::wstring r = L"Saved";
    int n = 0; // Windows' own reading of it, because Steam puts the quotes around the whole option
    if (auto a = CommandLineToArgvW(command_line, &n)) {
        for (int i = 0; i < n; ++i) {
            std::wstring s = a[i];
            if (_wcsnicmp(s.c_str(), key.c_str(), key.size())) continue;
            s.erase(0, key.size());
            if (!s.empty() && s.find_first_of(L"\\/:.\"") == s.npos) r = L"Saved_" + s;
            break;
        }
        LocalFree(a);
    }
    return r;
}
std::wstring profile() { return profile(GetCommandLineW()); }
std::wstring folder(const std::wstring& profile) {
    PWSTR p = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)))
        r = std::wstring(p) + L"\\Voyage\\" + profile + L"\\SaveGames";
    CoTaskMemFree(p);
    return r;
}
std::string stamp() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char n[40];
    snprintf(n, sizeof n, "%04d-%02d-%02d_%02d-%02d-%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    return n;
}
} // namespace saves
