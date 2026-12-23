#include "files.h"
#include "util.h"
#include <windows.h>
#include <algorithm>
#include <thread>

namespace manager {
std::string text(const fs::path& p) { return util::narrow(p.wstring()); }
bool same(std::string_view a, std::string_view b) { return same(util::widen(a), util::widen(b)); }
bool same(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.data(), (int)a.size(), b.data(), (int)b.size(), TRUE) == CSTR_EQUAL;
}
bool plain(std::string_view s) {
    return std::none_of(s.begin(), s.end(), [](char c) { return c < 32 || c > 126; });
}

bool bad_name(std::wstring_view n) {
    if (n.empty() || n.back() == L' ' || n.back() == L'.') return true;
    for (wchar_t c : n)
        if (c < 32 || wcschr(L"<>:\"|?*/\\", c)) return true;
    auto base = n.substr(0, n.find(L'.')); // "nul.txt" is the device too
    while (!base.empty() && base.back() == L' ') base.remove_suffix(1);
    auto is = [&](std::wstring_view w) { return same(std::wstring(base), std::wstring(w)); };
    for (auto w : {L"CON", L"PRN", L"AUX", L"NUL", L"CLOCK$", L"CONIN$", L"CONOUT$"})
        if (is(w)) return true;
    return base.size() == 4 &&
           (same(std::wstring(base.substr(0, 3)), L"COM") || same(std::wstring(base.substr(0, 3)), L"LPT")) &&
           wcschr(L"0123456789\u00B9\u00B2\u00B3", base[3]);
}
std::string bad_path(std::string_view p) {
    if (p.empty()) return "a file without a name";
    if (p[0] == '/' || p[0] == '\\') return "an absolute path";
    if (p.find(':') != p.npos) return "a drive letter or a colon";
    while (!p.empty()) {
        size_t e = p.find_first_of("/\\");
        auto part = p.substr(0, e);
        p = e == p.npos ? std::string_view{} : p.substr(e + 1);
        if (part == "..") return "a path that leads out of its folder";
        if (part.empty() || part == ".") continue;
        if (bad_name(util::widen(part))) return "a file name Windows does not allow";
    }
    return "";
}
bool is_link(const fs::path& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
}

std::vector<Entry> tree(const fs::path& dir, size_t max) {
    std::vector<Entry> r;
    std::vector<fs::path> todo{{}};
    while (!todo.empty()) {
        auto rel = std::move(todo.back());
        todo.pop_back();
        WIN32_FIND_DATAW d;
        HANDLE h = FindFirstFileExW((dir / rel / L"*").c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, 0);
        if (h == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_NOT_FOUND || !fs::exists(dir)) continue;
            throw Error("The folder " + text(dir / rel) + " cannot be read.");
        }
        do {
            if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
            Entry e{dir / rel / d.cFileName, rel / d.cFileName, (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0,
                (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0,
                (uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow};
            if (e.dir && !e.link) todo.push_back(e.rel);
            r.push_back(std::move(e));
            if (r.size() > max) {
                FindClose(h);
                throw Error("The folder " + text(dir) + " holds more than " + std::to_string(max) + " files.");
            }
        } while (FindNextFileW(h, &d));
        FindClose(h);
    }
    return r;
}
uint64_t size_of(const fs::path& dir) {
    uint64_t n = 0;
    for (auto& e : tree(dir))
        if (!e.dir) n += e.size;
    return n;
}
std::vector<fs::path> children(const fs::path& dir, bool folders) {
    std::vector<fs::path> r;
    std::error_code ec;
    for (fs::directory_iterator i(dir, ec), end; !ec && i != end; i.increment(ec)) {
        std::error_code e;
        if (i->is_directory(e) == folders) r.push_back(i->path());
    }
    std::sort(r.begin(), r.end(), [](auto& a, auto& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    return r;
}

bool move_folder(const fs::path& from, const fs::path& to) {
    for (int i = 0;; ++i) {
        if (MoveFileExW(from.c_str(), to.c_str(), 0)) return true;
        DWORD e = GetLastError();
        if (i == 30 || (e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION && e != ERROR_LOCK_VIOLATION))
            return false;
        if (GetFileAttributesW(to.c_str()) != INVALID_FILE_ATTRIBUTES) return false;
        Sleep(100);
    }
}
void remove_tree(const fs::path& p) {
    if (is_link(p)) {
        if (!RemoveDirectoryW(p.c_str())) DeleteFileW(p.c_str());
        return;
    }
    std::vector<Entry> all;
    try {
        all = tree(p);
    } catch (const Error&) {}
    auto drop = [](const fs::path& f, bool dir) {
        for (int i = 0; i < 10; ++i) {
            if (dir ? RemoveDirectoryW(f.c_str()) : DeleteFileW(f.c_str())) return;
            DWORD e = GetLastError();
            if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND || e == ERROR_DIRECTORY) return;
            if (e == ERROR_ACCESS_DENIED) SetFileAttributesW(f.c_str(), FILE_ATTRIBUTE_NORMAL); // it may be read-only
            if (i) Sleep(50);
        }
    };
    for (size_t i = all.size(); i-- > 0;) drop(all[i].path, all[i].dir);
    drop(p, GetFileAttributesW(p.c_str()) & FILE_ATTRIBUTE_DIRECTORY);
}
void make_folder(const fs::path& p) {
    std::error_code ec;
    fs::create_directories(p, ec);
    if (!fs::is_directory(p, ec))
        throw Error("The folder " + text(p) + " cannot be made. Is the game folder write-protected?");
}
void copy_tree(const fs::path& from, const fs::path& to, const std::function<bool(const Entry&)>& want) {
    make_folder(to);
    std::vector<fs::path> skipped;
    for (auto& e : tree(from)) {
        auto under = [&](const fs::path& s) {
            return std::mismatch(s.begin(), s.end(), e.rel.begin(), e.rel.end()).first == s.end();
        };
        if (std::any_of(skipped.begin(), skipped.end(), under)) continue;
        if (want && !want(e)) {
            if (e.dir) skipped.push_back(e.rel);
            continue;
        }
        if (e.link) throw Error(text(e.path) + " is a link. Keel copies only real files and folders.");
        if (e.dir)
            make_folder(to / e.rel);
        else if (!CopyFileW(e.path.c_str(), (to / e.rel).c_str(), FALSE))
            throw Error(text(e.path) + " could not be copied (Windows error " + std::to_string(GetLastError()) + ").");
    }
}
bool can_write(const fs::path& dir) {
    auto f = dir / (L".keel-write-test-" + std::to_wstring(GetCurrentProcessId()));
    HANDLE h =
        CreateFileW(f.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

static std::wstring quoted(const std::wstring& a) { // as CommandLineToArgvW takes it apart again
    if (!a.empty() && a.find_first_of(L" \t\"") == a.npos) return a;
    std::wstring r = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        r.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\') += c;
        slashes = 0;
    }
    return r.append(slashes * 2, L'\\') + L"\"";
}
Answer run(const fs::path& exe, const std::vector<std::wstring>& args, const fs::path& folder,
    const std::function<bool()>& watch) {
    SECURITY_ATTRIBUTES pass{sizeof pass, nullptr, TRUE};
    HANDLE in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &pass, OPEN_EXISTING, 0, nullptr);
    HANDLE out[2]{}, err[2]{};
    for (auto p : {out, err}) CreatePipe(&p[0], &p[1], &pass, 0), SetHandleInformation(p[0], HANDLE_FLAG_INHERIT, 0);
    std::wstring line = quoted(exe.wstring());
    for (auto& a : args) line += L" " + quoted(a);
    STARTUPINFOW si{sizeof si};
    si.dwFlags = STARTF_USESTDHANDLES, si.hStdInput = in, si.hStdOutput = out[1], si.hStdError = err[1];
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(
        exe.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &si, &pi);
    DWORD why = GetLastError();
    for (HANDLE h : {in, out[1], err[1]}) CloseHandle(h);
    if (!ok) {
        CloseHandle(out[0]), CloseHandle(err[0]);
        throw Error(text(exe) + " could not be started (Windows error " + std::to_string(why) + ").");
    }
    Answer a;
    auto stop = [&] { a.stopped = true, TerminateProcess(pi.hProcess, 1); };
    auto read = [&](HANDLE h, std::string& to) {
        char b[8192];
        DWORD n;
        while (ReadFile(h, b, sizeof b, &n, nullptr) && n)
            if (to.size() < (64u << 20))
                to.append(b, n);
            else
                TerminateProcess(pi.hProcess, 1); // no honest answer is that long
    };
    std::thread t1(read, out[0], std::ref(a.out)), t2(read, err[0], std::ref(a.err));
    const auto end = GetTickCount64() + 10 * 60 * 1000;
    while (WaitForSingleObject(pi.hProcess, 100) == WAIT_TIMEOUT)
        if (GetTickCount64() > end || (watch && !watch())) {
            stop();
            WaitForSingleObject(pi.hProcess, 5000);
            break;
        }
    t1.join(), t2.join();
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    a.code = (int)code;
    for (HANDLE h : {pi.hProcess, pi.hThread, out[0], err[0]}) CloseHandle(h);
    return a;
}
fs::path tar() {
    wchar_t s[MAX_PATH]{};
    GetSystemDirectoryW(s, MAX_PATH);
    return fs::path(s) / L"tar.exe";
}

Scratch::Scratch(const fs::path& parent) {
    static int n;
    dir = parent / (L"keel-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) +
                       L"-" + std::to_wstring(++n));
    make_folder(dir);
}
Scratch::~Scratch() { remove_tree(dir); }
fs::path temp_folder() {
    std::error_code ec;
    auto p = fs::temp_directory_path(ec);
    if (ec) throw Error("Windows has no temporary folder.");
    return p;
}
Lock::Lock(const fs::path& root) {
    make_folder(root / "state");
    for (int i = 0;; ++i) {
        file = CreateFileW((root / "state" / "manager.lock").c_str(), GENERIC_WRITE | DELETE, 0, nullptr, OPEN_ALWAYS,
            FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (file != INVALID_HANDLE_VALUE) return;
        DWORD e = GetLastError();
        if (e != ERROR_SHARING_VIOLATION && e != ERROR_ACCESS_DENIED && e != ERROR_DELETE_PENDING)
            throw Error(
                "The folder " + text(root / "state") + " cannot be written. Is the game folder write-protected?");
        if (i == 20)
            throw Error(
                e == ERROR_ACCESS_DENIED
                    ? "The folder " + text(root / "state") + " cannot be written. Is the game folder write-protected?"
                    : "Another Keel tool is changing the mods right now. Try again when it is done.");
        Sleep(100);
    }
}
Lock::~Lock() { CloseHandle(file); }
} // namespace manager
