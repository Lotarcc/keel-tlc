#include "settings.h"
#include "util.h"
#include <windows.h>
#include <algorithm>
#include <charconv>
#include <cmath>

namespace settings {
static const std::pair<const char*, Type> TYPES[] = {{"toggle", Type::Toggle}, {"number", Type::Number},
    {"choice", Type::Choice}, {"key", Type::Key}, {"color", Type::Color}, {"text", Type::Text}};
const char* type_name(Type t) {
    for (auto& [n, x] : TYPES)
        if (x == t) return n;
    return "text";
}
static bool number(std::string_view s, double& d) {
    s = util::trim(s);
    auto [e, ec] = std::from_chars(s.data(), s.data() + s.size(), d);
    return ec == std::errc{} && e == s.data() + s.size() && std::isfinite(d);
}
static std::string print(double d) {
    char b[32];
    auto [e, ec] = std::to_chars(b, b + sizeof b, d);
    return std::string(b, e);
}

bool check(const Setting& s, std::string& v) {
    v = util::trim(v);
    auto is = [&](std::initializer_list<const char*> l) {
        return std::any_of(l.begin(), l.end(), [&](auto w) { return !_stricmp(v.c_str(), w); });
    };
    switch (s.type) {
    case Type::Toggle:
        if (is({"true", "1", "yes", "on"})) return v = "true", true;
        if (is({"false", "0", "no", "off"})) return v = "false", true;
        return false;
    case Type::Number: {
        double d;
        if (!number(v, d)) return false;
        if (s.min < s.max) d = std::clamp(d, s.min, s.max);
        if (s.step > 0) { // to the nearest step, without 0.30000000000000004
            d = s.min + std::round((d - s.min) / s.step) * s.step;
            if (s.min < s.max && d > s.max) d -= s.step;
            d = std::round(d * 1e9) / 1e9;
        }
        return v = print(d), true;
    }
    case Type::Choice:
        for (auto& c : s.choices)
            if (!_stricmp(c.c_str(), v.c_str())) return v = c, true;
        return false;
    case Type::Key: return !v.empty() && v.find_first_of(" \t=;#[]") == v.npos;
    case Type::Color: {
        size_t h = v.starts_with('#');
        if (v.size() - h != 6 && v.size() - h != 8) return false;
        if (v.find_first_not_of("0123456789abcdefABCDEF", h) != v.npos) return false;
        return v = "#" + v.substr(h), true;
    }
    case Type::Text: return v.find_first_of("\r\n") == v.npos;
    }
    return false;
}

std::vector<Setting> parse(std::string_view t, std::vector<std::string>& errors) {
    std::vector<Setting> r;
    std::vector<std::string> lines; // each setting's own default, checked once the rest of it is known
    if (t.starts_with("\xEF\xBB\xBF")) t.remove_prefix(3);
    int n = 0;
    auto bad = [&](const std::string& s) { errors.push_back("line " + std::to_string(n) + ": " + s); };
    while (!t.empty()) {
        size_t e = t.find('\n');
        auto l = util::trim(t.substr(0, e));
        t = e == t.npos ? std::string_view{} : t.substr(e + 1), ++n;
        if (l.empty() || l[0] == '#' || l[0] == ';') continue;
        if (l[0] == '[') {
            auto k = l.back() == ']' ? util::trim(l.substr(1, l.size() - 2)) : std::string_view{};
            if (k.empty()) {
                bad("expected [name.of.setting]");
                continue;
            }
            if (std::any_of(r.begin(), r.end(), [&](auto& s) { return s.key == k; }))
                bad("[" + std::string(k) + "] is there twice");
            r.push_back({}), r.back().key = r.back().name = k;
            continue;
        }
        size_t q = l.find('=');
        if (q == l.npos || r.empty()) {
            bad(r.empty() ? "a value outside any setting" : "expected key = value");
            continue;
        }
        auto k = util::trim(l.substr(0, q)), v = util::trim(l.substr(q + 1));
        auto& s = r.back();
        auto num = [&](double& d) {
            if (!number(v, d)) bad(std::string(k) + " needs a number");
        };
        if (k == "type") {
            auto i = std::find_if(std::begin(TYPES), std::end(TYPES), [&](auto& x) { return v == x.first; });
            if (i == std::end(TYPES))
                bad("unknown type '" + std::string(v) + "', expected toggle, number, choice, key, color or text");
            else
                s.type = i->second;
        } else if (k == "default")
            s.value = v;
        else if (k == "name")
            s.name = v;
        else if (k == "about")
            s.about = v;
        else if (k == "group")
            s.group = v;
        else if (k == "min")
            num(s.min);
        else if (k == "max")
            num(s.max);
        else if (k == "step")
            num(s.step);
        else if (k == "restart")
            s.restart = v == "true";
        else if (k == "choices")
            while (!v.empty()) {
                size_t c = v.find(',');
                if (auto w = util::trim(v.substr(0, c)); !w.empty()) s.choices.emplace_back(w);
                v = c == v.npos ? std::string_view{} : v.substr(c + 1);
            }
        else
            bad("unknown entry '" + std::string(k) + "'");
    }
    std::erase_if(r, [&](Setting& s) {
        if (s.type == Type::Choice && s.choices.empty()) return errors.push_back("[" + s.key + "] needs choices"), true;
        if (check(s, s.value) || (s.type == Type::Text && s.value.empty())) return false;
        return errors.push_back("[" + s.key + "] default '" + s.value + "' does not fit the type " + type_name(s.type)),
               true;
    });
    return r;
}

std::string write(const Values& all) {
    std::string r, open;
    for (auto& [k, v] : all) // keys without a section must come before the first section
        if (k.find('.') == k.npos) r += k + " = " + v + "\n";
    for (auto& [k, v] : all) {
        size_t d = k.find('.');
        if (d == k.npos) continue;
        if (auto s = k.substr(0, d); s != open || open.empty()) r += (r.empty() ? "[" : "\n[") + s + "]\n", open = s;
        r += k.substr(d + 1) + " = " + v + "\n";
    }
    return r;
}
} // namespace settings
