// The mods in a game's keel\mods: listing, switching on and off, removing, and the player's settings.
#pragma once
#include "check.h"
#include "game.h"
#include "settings.h"
#include <string>
#include <vector>

namespace manager {
struct Mod : Contents {
    fs::path folder;
    bool enabled = true;
    std::string state;   // running, off, stopped, restart, or unknown while the game does not run
    std::string problem; // why it is not running
    std::vector<std::string> needed_by;
    uint64_t size = 0;
};
std::vector<Mod> list(const Game&);
Mod& pick(std::vector<Mod>&, const std::string& name); // by id or by the name players see; throws Error

// Goes through the running game if there is one, so that it happens at once. Returns what to tell the player.
std::string switch_mod(const Game&, const std::string& name, bool on);
// Makes exactly these mods the ones that are on. Returns the ids that are not installed.
std::vector<std::string> switch_to(const Game&, const std::vector<std::string>& ids, std::vector<std::string>& notes);

struct Removed {
    Mod mod;
    fs::path to;
    std::vector<std::string> kept; // settings that were saved for later
};
Removed remove(const Game&, const std::string& name);
void unlink_paks(const Game&, const std::string& id); // Content\Paks\~keel\<id>, made by the loader

struct Option : settings::Setting { // value: what counts now; before: what counts without the player's own choice
    std::string before;
};
std::vector<Option> options(const Game&, const Mod&);
Option set_option(
    const Game&, const Mod&, const std::string& key, const std::string* value); // null: back to the default

// Players used to edit config.ini in the mod's folder. Saves such changes in keel\config\<Id>.ini, where updates leave them alone.
std::vector<std::string> rescue_settings(const Game&, const Mod& old, const fs::path& update = {});
void remember_shipped(const Game&, const std::string& id, const fs::path& folder);
fs::path player_config(const Game&, const std::string& id);
std::string join(const std::vector<std::string>&, std::string_view between = ", ");
} // namespace manager
