// One zip for a bug report, without the player's name, PC name or Steam number in it.
#pragma once
#include "mods.h"
#include <string>
#include <vector>

namespace manager {
struct Secret {
    std::wstring text, instead;
};
std::vector<Secret> secrets_of_this_pc();
std::string redact(std::string_view, const std::vector<Secret>&);
// unread: files that are there but could not be read, for example because another program holds them.
fs::path report(const Game&, const fs::path& out, const std::string& mods, const std::string& doctor,
    const std::vector<Secret>&, std::vector<std::string>& unread);
} // namespace manager
