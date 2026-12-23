#include "manifest.h"
#include "util.h"
#include <windows.h>
#include <algorithm>
#include <charconv>

namespace manifest {
static bool same(std::string_view a, std::string_view b) {
    return a.size() == b.size() && _strnicmp(a.data(), b.data(), a.size()) == 0;
}
static std::vector<std::string_view> split(std::string_view s, char by) {
    std::vector<std::string_view> r;
    while (!s.empty()) {
        size_t e = s.find(by);
        if (auto w = util::trim(s.substr(0, e)); !w.empty()) r.push_back(w);
        s = e == s.npos ? std::string_view{} : s.substr(e + 1);
    }
    return r;
}

std::optional<Version> parse_version(std::string_view s) {
    s = util::trim(s);
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.remove_prefix(1);
    s = s.substr(0, s.find('+'));
    Version v;
    if (size_t d = s.find('-'); d != s.npos) {
        v.pre = s.substr(d + 1);
        s = s.substr(0, d);
        if (v.pre.empty()) return {};
    }
    for (int i = 0;; ++i) {
        if (i == 3) return {};
        auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v.part[i]);
        if (ec != std::errc{} || v.part[i] < 0) return {};
        s.remove_prefix(end - s.data());
        if (s.empty()) return v;
        if (s[0] != '.') return {};
        s.remove_prefix(1);
    }
}
static int compare_pre(std::string_view a, std::string_view b) { // as semver.org has it: numbers by value, before words
    if (a.empty() || b.empty()) return a.empty() - b.empty();
    auto x = split(a, '.'), y = split(b, '.');
    for (size_t i = 0; i < x.size() && i < y.size(); ++i) {
        auto number = [](std::string_view s, long long& n) {
            auto [e, ec] = std::from_chars(s.data(), s.data() + s.size(), n);
            return ec == std::errc{} && e == s.data() + s.size();
        };
        long long m = 0, n = 0;
        bool p = number(x[i], m), q = number(y[i], n);
        int c = p && q ? (m > n) - (m < n) : p != q ? (p ? -1 : 1) : x[i].compare(y[i]);
        if (c) return c < 0 ? -1 : 1;
    }
    return (x.size() > y.size()) - (x.size() < y.size());
}
int compare(const Version& a, const Version& b) {
    for (int i = 0; i < 3; ++i)
        if (a.part[i] != b.part[i]) return a.part[i] < b.part[i] ? -1 : 1;
    return compare_pre(a.pre, b.pre);
}
std::string str(const Version& v) {
    auto s = std::to_string(v.part[0]) + "." + std::to_string(v.part[1]) + "." + std::to_string(v.part[2]);
    return v.pre.empty() ? s : s + "-" + v.pre;
}

std::optional<Need> parse_need(std::string_view s) {
    s = util::trim(s);
    size_t e = s.find_first_of("<>=");
    Need n;
    n.id = util::trim(s.substr(0, e));
    if (n.id.empty()) return {};
    while (e != s.npos) {
        size_t v = s.find_first_not_of("<>=", e);
        if (v == s.npos) return {};
        std::string op(s.substr(e, v - e));
        if (op != ">=" && op != ">" && op != "<" && op != "<=" && op != "=") return {};
        e = s.find_first_of("<>=", v);
        auto ver = parse_version(s.substr(v, e == s.npos ? e : e - v));
        if (!ver) return {};
        n.limits.push_back({op, *ver});
    }
    return n;
}
bool meets(const Version& v, const Need& n) {
    return std::all_of(n.limits.begin(), n.limits.end(), [&](auto& l) {
        int c = compare(v, l.v);
        return l.op == ">=" ? c >= 0 : l.op == ">" ? c > 0 : l.op == "<" ? c < 0 : l.op == "<=" ? c <= 0 : c == 0;
    });
}
std::string str(const Need& n) {
    std::string s = n.id;
    for (auto& l : n.limits) s += " " + l.op + " " + str(l.v);
    return s;
}

Manifest read(std::string_view ini, std::string_view id) {
    Manifest m;
    m.id = m.name = id;
    auto all = util::parse_ini(ini);
    auto get = [&](const char* k, std::string& out) {
        if (auto i = all.find(std::string("mod.") + k); i != all.end() && !i->second.empty()) out = i->second;
    };
    auto list = [&](const char* k, std::vector<Need>& out) {
        std::string s;
        get(k, s);
        for (auto w : split(s, ',')) {
            auto n = parse_need(w);
            if (n)
                out.push_back(*n);
            else
                m.problems.push_back(
                    std::string(k) + ": cannot read '" + std::string(w) + "', expected for example OtherMod >= 1.2");
        }
    };
    get("name", m.name), get("version", m.version), get("author", m.author), get("about", m.about);
    get("homepage", m.homepage), get("license", m.license), get("keel", m.keel), get("update", m.update);
    list("requires", m.needs), list("conflicts", m.clashes);
    std::string s;
    get("after", s);
    for (auto w : split(s, ',')) m.after.emplace_back(w);
    s.clear();
    get("actor", s);
    for (auto w : split(s, ','))
        if (w.starts_with("/") && w.find('.') != w.npos)
            m.actors.emplace_back(w);
        else
            m.problems.push_back("actor: '" + std::string(w) + "' is not a full path like /Game/Dir/BP_X.BP_X_C");
    s.clear();
    get("priority", s);
    if (!s.empty()) {
        auto [e, ec] = std::from_chars(s.data(), s.data() + s.size(), m.priority);
        if (ec != std::errc{} || *e) m.priority = 100, m.problems.push_back("priority: '" + s + "' is not a number");
    }
    if (!m.version.empty() && !parse_version(m.version))
        m.problems.push_back("version: '" + m.version + "' is not like 1.2.3");
    if (!m.keel.empty() && !parse_version(m.keel)) m.problems.push_back("keel: '" + m.keel + "' is not like 1.2.3");
    return m;
}

Plan resolve(const std::vector<Candidate>& all, const Version& keel) {
    const size_t n = all.size();
    Plan r;
    r.blocked.resize(n);
    std::vector<bool> on(n);
    for (size_t i = 0; i < n; ++i) on[i] = all[i].on;
    auto find = [&](std::string_view id) {
        for (size_t i = 0; i < n; ++i)
            if (same(all[i].mod->id, id)) return i;
        return n;
    };
    auto before = [&](size_t a, size_t b) { // among mods that do not depend on each other
        auto &x = *all[a].mod, &y = *all[b].mod;
        return x.priority != y.priority ? x.priority < y.priority : _stricmp(x.id.c_str(), y.id.c_str()) < 0;
    };
    auto block = [&](size_t i, std::string why) { on[i] = false, r.blocked[i] = std::move(why); };

    for (size_t i = 0; i < n; ++i)
        if (auto v = on[i] ? parse_version(all[i].mod->keel) : std::nullopt; v && compare(keel, *v) < 0)
            block(i, "needs Keel " + str(*v) + " or newer");
    std::vector<size_t> sorted(n);
    for (size_t i = 0; i < n; ++i) sorted[i] = i;
    std::sort(sorted.begin(), sorted.end(), before);
    auto check_needs = [&] { // one that cannot run takes those with it that need it
        for (bool again = true; again;) {
            again = false;
            for (size_t i = 0; i < n; ++i)
                for (auto& d : all[i].mod->needs) {
                    if (!on[i]) break;
                    size_t k = find(d.id);
                    std::string why;
                    if (k == n)
                        why = "needs " + str(d) + ", which is not installed";
                    else if (!all[k].on)
                        why = "needs " + all[k].mod->name + ", which is off";
                    else if (!on[k])
                        why = "needs " + all[k].mod->name + ", which cannot run";
                    else if (auto v = parse_version(all[k].mod->version); !d.limits.empty() && (!v || !meets(*v, d)))
                        why = "needs " + str(d) + ", but " +
                              (all[k].mod->version.empty() ? "an unknown version" : all[k].mod->version) +
                              " is installed";
                    if (!why.empty()) block(i, why), again = true;
                }
        }
    };
    check_needs();          // first, so that a mod that cannot run does not keep out one that clashes with it
    for (size_t i : sorted) // of two that clash, the one that would load first stays
        for (size_t j : sorted) {
            if (i == j || !on[i] || !on[j]) continue;
            auto hits = [&](size_t a, size_t b) {
                auto v = parse_version(all[b].mod->version);
                return std::any_of(all[a].mod->clashes.begin(), all[a].mod->clashes.end(),
                    [&](auto& c) { return same(c.id, all[b].mod->id) && (c.limits.empty() || !v || meets(*v, c)); });
            };
            if (hits(i, j) || hits(j, i))
                block(before(i, j) ? j : i, "does not work together with " + all[before(i, j) ? i : j].mod->name),
                    check_needs();
        }
    std::vector<bool> done(n);
    auto waits = [&](size_t i, bool soft) { // for something that has not loaded yet
        for (auto& d : all[i].mod->needs)
            if (size_t k = find(d.id); k < n && !done[k]) return true;
        if (soft)
            for (auto& a : all[i].mod->after)
                if (size_t k = find(a); k < n && k != i && on[k] && !done[k]) return true;
        return false;
    };
    for (bool soft = true;;) {
        auto next =
            std::find_if(sorted.begin(), sorted.end(), [&](size_t i) { return on[i] && !done[i] && !waits(i, soft); });
        if (next != sorted.end()) {
            done[*next] = true, r.order.push_back(*next), soft = true;
            continue;
        }
        if (!soft) break;
        soft = false; // 'after' in a circle is only a wish; needing each other is a mistake
    }
    for (size_t i = 0; i < n; ++i)
        if (on[i] && !done[i]) block(i, "is in a circle of mods that need each other");
    return r;
}
} // namespace manifest
