#include "util.h"
#include "keel/keel_api.h"
#include <windows.h>
#include <cstdio>
#include <deque>
#include <mutex>

namespace util {
std::string narrow(std::wstring_view s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string r(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n, nullptr, nullptr);
    return r;
}
std::wstring widen(std::string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring r(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n);
    return r;
}
std::string_view trim(std::string_view s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == s.npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}
std::map<std::string, std::string> parse_ini(std::string_view t) {
    std::map<std::string, std::string> r;
    std::string sec;
    if (t.starts_with("\xEF\xBB\xBF")) t.remove_prefix(3);
    while (!t.empty()) {
        size_t e = t.find('\n');
        auto l = trim(t.substr(0, e));
        t = e == t.npos ? std::string_view{} : t.substr(e + 1);
        if (l.empty() || l[0] == '#' || l[0] == ';') continue;
        if (l[0] == '[' && l.back() == ']') {
            sec = std::string(trim(l.substr(1, l.size() - 2)));
            continue;
        }
        size_t q = l.find('=');
        if (q == l.npos) continue;
        std::string k(trim(l.substr(0, q)));
        if (k.empty()) continue;
        r[sec.empty() ? k : sec + "." + k] = std::string(trim(l.substr(q + 1)));
    }
    return r;
}
std::string read_file(const std::wstring& p) {
    FILE* f = nullptr;
    f = _wfsopen(p.c_str(), L"rb", _SH_DENYNO); // also while somebody writes it, such as the log
    if (!f) return {};
    std::string r;
    char b[8192];
    while (size_t n = fread(b, 1, sizeof b, f)) r.append(b, n);
    fclose(f);
    return r;
}
bool write_file(const std::wstring& p, std::string_view d) {
    std::wstring tmp = p + L".tmp";
    FILE* f = nullptr;
    if (_wfopen_s(&f, tmp.c_str(), L"wb") || !f) return false;
    bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
    ok &= fclose(f) == 0;
    return ok && MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING);
}
std::vector<int> parse_pattern(std::string_view s) {
    std::vector<int> r;
    bool solid = false;
    auto hex = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
    };
    for (size_t i = 0; i < s.size();) {
        if (s[i] == ' ') {
            ++i;
            continue;
        }
        size_t e = s.find(' ', i);
        auto w = s.substr(i, e == s.npos ? e : e - i);
        i += w.size();
        if (w == "?" || w == "??") {
            r.push_back(-1);
            continue;
        }
        if (w.size() != 2 || hex(w[0]) < 0 || hex(w[1]) < 0) return {};
        r.push_back(hex(w[0]) * 16 + hex(w[1]));
        solid = true;
    }
    return solid ? r : std::vector<int>{};
}
int copy_out(std::string_view s, char* out, int cap) {
    if (out && cap > 0) {
        size_t n = s.size() < (size_t)cap - 1 ? s.size() : (size_t)cap - 1;
        memcpy(out, s.data(), n);
        out[n] = 0;
    }
    return (int)s.size();
}

// ---------------------------------------------------------------- log
static std::mutex mu;
static FILE* file;
static std::wstring file_name;
static std::deque<std::string> ring;
static size_t written;
static std::string last; // a line that repeats is counted instead of written again and again
static int repeats;
static uint64_t last_time;
enum : size_t { MaxFile = 10 << 20 };

static void open_file() {
    if (file) fclose(file);
    MoveFileExW(file_name.c_str(), (file_name + L".prev").c_str(), MOVEFILE_REPLACE_EXISTING);
    file = _wfsopen(file_name.c_str(), L"wb", _SH_DENYWR);
    written = 0;
}
void log_open(const std::wstring& p) {
    std::lock_guard l(mu);
    file_name = p;
    open_file();
}
static void put(std::string s) {
    if (file) {
        fwrite(s.data(), 1, s.size(), file);
        fputc('\n', file);
        fflush(file); // a crash must not take the last lines with it
        if ((written += s.size() + 1) > MaxFile) open_file();
    }
    ring.push_back(std::move(s));
    if (ring.size() > 500) ring.pop_front();
}
void log(std::string_view who, int level, std::string_view text) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char h[64];
    snprintf(h, sizeof h, "%02d:%02d:%02d.%03d %s ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
        level == KEEL_LOG_ERROR  ? "ERROR"
        : level == KEEL_LOG_WARN ? "WARN "
                                 : "INFO ");
    std::string s = "[" + std::string(who) + "] " + std::string(text);
    std::lock_guard l(mu);
    uint64_t now = GetTickCount64();
    if (s == last && now - last_time < 5000) {
        ++repeats;
        return;
    }
    if (repeats) put(std::string(h) + "(the line above " + std::to_string(repeats) + " more times)");
    repeats = 0, last = s, last_time = now;
    put(h + s);
}
std::string log_tail(size_t n) {
    std::lock_guard l(mu);
    std::string r;
    for (size_t i = ring.size() > n ? ring.size() - n : 0; i < ring.size(); ++i) r += ring[i] + "\n";
    return r;
}
} // namespace util
