// The game as the tools see it from outside: where it is, whether it runs, what the loader wrote down about itself.
#pragma once
#include "files.h"
#include "manifest.h"
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace manager {
struct Places { // where to look for the game; tests fill in their own
    fs::path exe_folder;
    std::vector<fs::path> steam;
    fs::path epic; // the folder with the launcher's manifests
    static Places of_this_pc();
};
class Game {
public:
    fs::path folder; // ...\Voyage, the one the store made
    fs::path win64, root;
    std::string store; // steam, epic or manual

    static Game at(const fs::path&); // any folder from ...\Voyage down to keel; throws Error
    static Game find(const Places&, const std::optional<fs::path>& given = {});

    std::string keel() const; // installed version, empty if there is none
    manifest::Version keel_version() const;
    unsigned long running() const; // process id, 0 if it does not run
    bool any_copy_running() const; // this one or another installation of the game
};
// What the loader said at its last start; keys like "keel.phase", "mod.DockCrane.state".
struct Status {
    std::map<std::string, std::string> all;
    bool live = false; // it is about the game that runs now
    explicit Status(const Game&);
    std::string operator[](const std::string&) const;
};

using Reasons = std::map<std::string, std::string>; // of mods that are off: id -> why
Reasons read_disabled(const Game&);
void write_disabled(const Game&, const Reasons&);

// Sends one command to the running game. Empty optional if there is nobody to talk to; why says what is wrong then.
std::optional<std::string> ask_game(const Game*, const std::string& line, std::string& why);
std::vector<fs::path> steam_libraries(const fs::path& steam);
std::string file_version(const fs::path&); // "0.9.0" of a DLL or program, or empty
} // namespace manager
