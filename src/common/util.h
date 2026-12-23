#pragma once
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace util {
std::string narrow(std::wstring_view);
std::wstring widen(std::string_view);
std::string_view trim(std::string_view);
// "[section]" + "key = value"; keys are "section.key" (or "key" before any section). '#' and ';' start comment lines.
std::map<std::string, std::string> parse_ini(std::string_view);
std::string read_file(const std::wstring&);
bool write_file(const std::wstring&, std::string_view);
// "48 8B ?? 05" -> value, or -1 for a wildcard. Empty on a syntax error.
std::vector<int> parse_pattern(std::string_view);
int copy_out(std::string_view, char* out, int cap);

void log_open(const std::wstring& path);
void log(std::string_view who, int level, std::string_view text);
std::string log_tail(size_t lines);
} // namespace util
