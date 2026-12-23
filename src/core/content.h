// Content from the mods folder: new items, skills and other data assets, edits to existing ones, textures, cooked paks.
#pragma once
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace content {
struct Entry {
    std::string key, value;
    int line = 0;
    bool add = false, done = false;
};
struct Section {
    std::string kind, name;
    int line = 0;
    std::vector<Entry> entries;
};
// "[kind Name]" sections with "key = value" and "key += value" lines. An indented line continues the value above it.
std::vector<Section> parse(std::string_view text, std::vector<std::string>& errors);
// Replaces every @name with what resolve returns, quoted. "@@" is a plain @.
std::string expand(std::string_view value, const std::function<std::string(const std::string&)>& resolve);

// Before the engine looks for pak files: links the paks folder of every wanted mod into the game's own pak folder.
void link_paks(const std::wstring& root, const std::set<std::wstring>& mods);
void add(const std::string& mod, const std::wstring& dir); // reads content\*.ini; the work happens in tick()
void tick(double now);
std::string problem(const std::string& mod);
std::string conflicts(); // properties that more than one mod sets
std::string describe();
} // namespace content
