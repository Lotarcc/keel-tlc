// Development tool: while loaded, the game cannot write, move or delete anything in its SaveGames folder. The test profile (game.ps1 -TestProfile) is exempt.
#include <keel/keel.hpp>
#include <windows.h>
#include <atomic>
#include <cwctype>

static decltype(&CreateFileW) create_file;
static decltype(&MoveFileExW) move_file;
static decltype(&DeleteFileW) delete_file;
static decltype(&ReplaceFileW) replace_file;
static std::atomic<int> blocked;
static bool save_path(const wchar_t* p) {
    if (!p) return false;
    std::wstring s(p);
    for (auto& c : s) c = c == L'/' ? L'\\' : (wchar_t)towlower(c);
    // the separate test profile
    if (s.find(L"\\voyage\\saved_keeltest\\") != s.npos && s.find(L"..") == s.npos) return false;
    return s.find(L"\\savegames\\") != s.npos || s.find(L"\\savegamebackups\\") != s.npos;
}
static BOOL deny() {
    ++blocked;
    SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
}
static HANDLE WINAPI on_create(
    LPCWSTR p, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD how, DWORD fl, HANDLE t) {
    if (((access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA | DELETE)) ||
            how == CREATE_ALWAYS || how == TRUNCATE_EXISTING) &&
        save_path(p)) {
        deny();
        return INVALID_HANDLE_VALUE;
    }
    return create_file(p, access, share, sa, how, fl, t);
}
static BOOL WINAPI on_move(LPCWSTR a, LPCWSTR b, DWORD f) {
    return save_path(a) || save_path(b) ? deny() : move_file(a, b, f);
}
static BOOL WINAPI on_delete(LPCWSTR a) { return save_path(a) ? deny() : delete_file(a); }
static BOOL WINAPI on_replace(LPCWSTR a, LPCWSTR b, LPCWSTR c, DWORD f, LPVOID x, LPVOID y) {
    return save_path(a) || save_path(b) ? deny() : replace_file(a, b, c, f, x, y);
}

KEEL_MOD {
    auto k = GetModuleHandleW(L"kernelbase.dll");
    auto at = [&](const char* n) { return (void*)GetProcAddress(k, n); };
    bool ok = keel::api->detour(keel::self, at("CreateFileW"), (void*)on_create, (void**)&create_file) &&
              keel::api->detour(keel::self, at("MoveFileExW"), (void*)on_move, (void**)&move_file) &&
              keel::api->detour(keel::self, at("DeleteFileW"), (void*)on_delete, (void**)&delete_file) &&
              keel::api->detour(keel::self, at("ReplaceFileW"), (void*)on_replace, (void**)&replace_file);
    if (!ok) throw keel::Error("could not protect the save folder");
    keel::command("saveguard", "how many save writes were blocked",
        [](std::string) { return "active, blocked " + std::to_string(blocked.load()); });
}
