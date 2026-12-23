#include "report.h"
#include "keel/version.h"
#include "pack.h"
#include "saves.h"
#include "util.h"
#include <windows.h>
#include <lmcons.h>
#include <algorithm>

namespace manager {
std::vector<Secret> secrets_of_this_pc() {
    std::vector<Secret> r;
    auto add = [&](std::wstring s, const wchar_t* instead) {
        if (!s.empty() && std::none_of(r.begin(), r.end(), [&](auto& x) { return same(x.text, s); }))
            r.push_back({std::move(s), instead});
    };
    wchar_t b[32768]{};
    DWORD n = UNLEN + 1;
    if (GetUserNameW(b, &n)) add(b, L"<user>");
    if (GetEnvironmentVariableW(L"USERPROFILE", b, (DWORD)std::size(b)))
        add(fs::path(b).filename().wstring(), L"<user>"); // may differ from the account's name
    for (auto kind : {ComputerNamePhysicalDnsHostname, ComputerNameNetBIOS})
        if (n = (DWORD)std::size(b); GetComputerNameExW(kind, b, &n)) add(b, L"<pc>");
    // the longer one first, in case one is part of the other
    std::stable_sort(r.begin(), r.end(), [](auto& a, auto& b) { return a.text.size() > b.text.size(); });
    return r;
}
static bool word(wchar_t c) { return IsCharAlphaNumericW(c); }
std::string redact(std::string_view raw, const std::vector<Secret>& secrets) {
    auto s = util::widen(raw);
    std::wstring r;
    auto digit = [&](size_t i) { return i < s.size() && s[i] >= L'0' && s[i] <= L'9'; };
    auto slash = [](wchar_t c) { return c == L'\\' || c == L'/'; };
    for (size_t i = 0; i < s.size();) {
        const bool start = !i || !word(s[i - 1]);
        if (digit(i) && (!i || !digit(i - 1))) { // a Steam number: 17 digits that start with 7656119
            size_t e = i;
            while (digit(e)) ++e;
            if (e - i == 17 && !s.compare(i, 7, L"7656119"))
                r += L"<steam-id>";
            else
                r.append(s, i, e - i);
            i = e;
            continue;
        }
        // whatever stands behind \Users\, also a shortened name like ABCDEF~1
        if (start && s.size() - i > 6 && same(s.substr(i, 5), L"Users") && slash(s[i + 5])) {
            size_t a = i + 5;
            while (a < s.size() && slash(s[a])) ++a; // some logs double the backslash
            size_t e = (std::min)(s.find_first_of(L"\\/\"'<>|:*?\r\n", a), s.size());
            // without another folder behind it the name could end at any space; then only up to there
            if (e == s.size() || !slash(s[e])) e = (std::min)(s.find_first_of(L" \t,;)", a), e);
            r.append(s, i, a - i);
            if (e > a) r += same(s.substr(a, e - a), L"Public") ? L"Public" : L"<user>";
            i = e;
            continue;
        }
        auto hit = !start ? secrets.end() : std::find_if(secrets.begin(), secrets.end(), [&](auto& x) {
            size_t n = x.text.size();
            return s.size() - i >= n && same(s.substr(i, n), x.text) && (i + n == s.size() || !word(s[i + n]));
        });
        if (hit != secrets.end())
            r += hit->instead, i += hit->text.size();
        else
            r += s[i++];
    }
    return util::narrow(r);
}
fs::path report(const Game& g, const fs::path& given, const std::string& mods, const std::string& doctor,
    const std::vector<Secret>& secrets, std::vector<std::string>& unread) {
    std::error_code ec;
    auto out =
        fs::absolute(given.empty() ? fs::path("keel-report-" + saves::stamp() + ".zip") : given, ec).lexically_normal();
    if (!same(out.extension().wstring(), L".zip")) throw Error("The report's name must end in .zip.");
    Scratch work(temp_folder());
    auto dir = work.dir / "keel-report";
    make_folder(dir);
    std::vector<std::wstring> names;
    auto add = [&](const wchar_t* name, std::string_view body) {
        if (!util::write_file(dir / name, redact(body, secrets)))
            throw Error("The report could not be written. Is the disk full?");
        names.push_back(name);
    };
    auto take = [&](const wchar_t* name, const fs::path& from) {
        auto s = util::read_file(from);
        const size_t most = 8 << 20; // the start and the end say the most
        if (s.size() > most)
            s = s.substr(0, most / 2) + "\n[... " + std::to_string(s.size() - most) + " bytes left out ...]\n" +
                s.substr(s.size() - most / 2);
        if (s.empty() && fs::exists(from, ec) && fs::file_size(from, ec)) {
            unread.push_back(text(name));
            s = "This file could not be read when the report was made.\n";
        }
        if (!s.empty()) add(name, s);
    };
    take(L"keel.log", g.root / "keel.log");
    take(L"keel.log.prev", g.root / "keel.log.prev");
    take(L"status.ini", g.root / "state" / "status.ini");
    take(L"disabled.ini", g.root / "state" / "disabled.ini");
    add(L"mods.txt", "keelctl " KEEL_VERSION ", Keel " + g.keel() + "\n\n" + mods);
    add(L"doctor.txt", doctor);
    std::string files;
    if (fs::is_directory(g.root / "mods", ec))
        for (auto& e : tree(g.root / "mods"))
            files += (e.dir ? text(e.rel) + "\\" + (e.link ? "  (link)" : "")
                            : text(e.rel) + "  " + std::to_string(e.size)) +
                     "\n";
    add(L"files.txt", files);
    make_archive(dir, names, out);
    return out;
}
} // namespace manager
