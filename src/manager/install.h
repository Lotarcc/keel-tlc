// Installs mods from an archive or a folder. Nothing in keel\mods changes before the whole mod was unpacked and looked at.
#pragma once
#include "mods.h"
#include <functional>
#include <string>
#include <vector>

namespace manager {
struct Limits {
    size_t files = 20000;
    uint64_t bytes = 2ull << 30;
};
struct Installed {
    Contents mod;
    std::string previous; // version that was there, "unknown" if it did not say, empty if there was none
    std::vector<std::string> warnings, kept;
    std::vector<std::string> left_out; // of a folder: what is not for players
};
struct NeedsConsent : Error { // there are DLLs in it, and nobody said yet that this is all right
    using Error::Error;
    struct Program {
        std::string id, name, version;
        std::vector<std::string> files;
    };
    std::vector<Program> programs;
};
// many: asked with the ids when there is more than one mod inside; false stops the installation.
// dlls: false refuses mods with a DLL in them with NeedsConsent, before anything is installed.
std::vector<Installed> install(const Game&, const fs::path& what,
    const std::function<bool(const std::vector<std::string>&)>& many, bool dlls = true, Limits = {});

// For install and the tests: checks the list of files first, then unpacks into an empty folder and checks what came out.
void unpack(const fs::path& archive, const fs::path& to, Limits = {});
struct Found {
    fs::path folder;
    std::string id;
    std::vector<std::string> left_out{};
};
std::vector<Found> find_mods(const fs::path& folder, const std::string& name);
bool for_players(const Entry&); // false for source code, compiler output and hidden files
} // namespace manager
