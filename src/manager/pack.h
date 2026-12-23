// For people who make mods: a new one to start from, and the archive players download.
#pragma once
#include "check.h"
#include <string>
#include <vector>

namespace manager {
struct Packed {
    fs::path file;
    std::string id, version;
    std::vector<std::string> files, left_out;
    std::vector<Finding> findings;
};
std::string id_of_folder(const fs::path& mod); // mod.ini's id, or the folder's name
// out may be empty: <Id>-<version>.zip in the current folder. Mistakes stop it unless anyway.
Packed pack(const fs::path& mod, fs::path out, bool anyway);
void make_archive(const fs::path& folder, const std::vector<std::wstring>& names, const fs::path& out); // .zip or .7z

enum class Kind { Cpp, Lua, Content };
fs::path make_new(const std::string& id, Kind, const fs::path& in, const fs::path& templates);
} // namespace manager
