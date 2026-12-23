// Named lists of the mods that are on: keel\profiles\<name>.ini
#pragma once
#include "mods.h"
#include <string>
#include <vector>

namespace manager {
struct Profile {
    std::string name;
    std::vector<std::string> mods;
};
std::vector<Profile> profiles(const Game&);
std::string active_profile(const Game&); // the one that equals what is on now, or empty
Profile save_profile(const Game&, const std::string& name);
Profile use_profile(const Game&, const std::string& name, std::vector<std::string>& notes);
void delete_profile(const Game&, const std::string& name);
Profile export_profile(const Game&, const fs::path& to); // what is on now, with versions, to give to somebody
Profile import_profile(const Game&, const fs::path& from, std::vector<std::string>& notes);
} // namespace manager
