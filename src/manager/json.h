// Writes JSON for the tools that read keelctl's answers. Only writing: Keel never reads JSON of others.
#pragma once
#include "util.h"
#include <charconv>
#include <cmath>
#include <concepts>
#include <string>
#include <string_view>
#include <vector>

namespace json {
inline std::string quote(std::string_view raw) {
    // there and back, so that bytes that are not UTF-8 (a mod.ini saved in an old encoding) cannot make the output invalid
    std::string r = "\"";
    for (char c : util::narrow(util::widen(raw))) {
        if (c == '"' || c == '\\')
            (r += '\\') += c;
        else if (c == '\n')
            r += "\\n";
        else if (c == '\t')
            r += "\\t";
        else if (c == '\r')
            r += "\\r";
        else if ((unsigned char)c < 32) {
            const char* hex = "0123456789abcdef";
            ((r += "\\u00") += hex[c >> 4]) += hex[c & 15];
        } else
            r += c;
    }
    return r += '"';
}
struct Raw { // finished JSON
    std::string text;
};
inline std::string value(const Raw& v) { return v.text; }
inline std::string value(std::string_view v) { return quote(v); }
inline std::string value(const std::string& v) { return quote(v); }
inline std::string value(const char* v) { return quote(v); }
inline std::string value(std::same_as<bool> auto v) { return v ? "true" : "false"; }
template <class N>
    requires(std::is_arithmetic_v<N> && !std::same_as<N, bool>)
std::string value(N v) {
    if constexpr (std::is_floating_point_v<N>)
        if (!std::isfinite(v)) return "0";
    char b[64];
    return std::string(b, std::to_chars(b, b + sizeof b, v).ptr);
}
template <class T> std::string value(const std::vector<T>& v) {
    std::string r = "[";
    for (auto& x : v) (r += r.size() > 1 ? "," : "") += value(x);
    return r + "]";
}
class Object {
    std::string s = "{";

public:
    template <class T> Object& put(std::string_view key, const T& v) {
        (((s += s.size() > 1 ? "," : "") += quote(key)) += ":") += value(v);
        return *this;
    }
    Raw done() const { return {s + "}"}; }
};
} // namespace json
