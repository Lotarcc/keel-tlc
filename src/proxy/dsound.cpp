// dsound.dll next to the game executable: Windows loads it instead of its own when the game starts. It passes every call
// on to Windows' dsound.dll, starts Keel on a thread of its own, and does nothing else.
#include <windows.h>
#include <string>

static HMODULE self;
static FARPROC real(const char* name) {
    static HMODULE dll = [] {
        std::wstring p(32768, 0);
        p.resize(GetSystemDirectoryW(p.data(), (UINT)p.size()));
        return LoadLibraryW((p + L"\\dsound.dll").c_str());
    }();
    return dll ? GetProcAddress(dll, name) : nullptr;
}
#define PASS_ON(name, params, args)                                                                                    \
    extern "C" HRESULT WINAPI keel_##name params {                                                                     \
        static auto call = (HRESULT(WINAPI*) params)real(#name);                                                       \
        return call ? call args : E_NOTIMPL;                                                                           \
    }
using P = void*;
PASS_ON(DirectSoundCreate, (P a, P b, P c), (a, b, c))
PASS_ON(DirectSoundEnumerateA, (P a, P b), (a, b))
PASS_ON(DirectSoundEnumerateW, (P a, P b), (a, b))
PASS_ON(DllGetClassObject, (P a, P b, P c), (a, b, c))
PASS_ON(DirectSoundCaptureCreate, (P a, P b, P c), (a, b, c))
PASS_ON(DirectSoundCaptureEnumerateA, (P a, P b), (a, b))
PASS_ON(DirectSoundCaptureEnumerateW, (P a, P b), (a, b))
PASS_ON(GetDeviceID, (P a, P b), (a, b))
PASS_ON(
    DirectSoundFullDuplexCreate, (P a, P b, P c, P d, P e, DWORD f, P g, P h, P i, P j), (a, b, c, d, e, f, g, h, i, j))
PASS_ON(DirectSoundCreate8, (P a, P b, P c), (a, b, c))
PASS_ON(DirectSoundCaptureCreate8, (P a, P b, P c), (a, b, c))
extern "C" HRESULT WINAPI keel_DllCanUnloadNow() { return S_FALSE; }

static std::wstring path_of(HMODULE m) {
    std::wstring p(32768, 0);
    p.resize(GetModuleFileNameW(m, p.data(), (DWORD)p.size()));
    return p;
}
static DWORD WINAPI start(void* path) {
    if (HMODULE m = LoadLibraryW((const wchar_t*)path))
        if (auto f = (void (*)())GetProcAddress(m, "keel_start")) f();
    return 0;
}
// Without Keel, the paks of its mods must not load either: takes away last session's links to them, never the files.
static void unlink_paks(const std::wstring& folder) {
    auto links = folder + L"..\\..\\Content\\Paks\\~keel";
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW((links + L"\\*").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return;
    do
        if (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) RemoveDirectoryW((links + L"\\" + d.cFileName).c_str());
    while (FindNextFileW(h, &d));
    FindClose(h);
    RemoveDirectoryW(links.c_str()); // only if nothing else is in it
}
BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    self = h;
    DisableThreadLibraryCalls(h);
    if (path_of(nullptr).find(L"-Win64-Shipping.exe") == std::wstring::npos) return TRUE;
    static std::wstring keel;
    auto folder = path_of(h);
    folder.resize(folder.find_last_of(L'\\') + 1);
    keel = folder + L"keel\\keel.dll";
    if (wcsstr(GetCommandLineW(), L"-nokeel") || GetFileAttributesW(keel.c_str()) == INVALID_FILE_ATTRIBUTES)
        unlink_paks(folder);
    else if (HANDLE t = CreateThread(nullptr, 0, start, keel.data(), 0, nullptr))
        CloseHandle(t);
    return TRUE;
}
