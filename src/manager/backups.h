// Copies of the player's saves: the ones the loader makes at every start and the ones made by hand.
#pragma once
#include "game.h"
#include <string>
#include <vector>

namespace manager {
struct
    Saves { // the folder that holds "Saved" (and "Saved_X" of a game started with -saveddirsuffix=X); tests use their own
    fs::path home;
    static Saves of_this_pc();
};
struct Backup {
    std::string name; // what 'restore' takes; with "Saved_X/" in front if it is not from the usual folder
    std::string time, kind;
    uint64_t size = 0;
    size_t files = 0;
    fs::path folder;
    std::wstring profile;
};
std::vector<Backup> backups(const Game&); // newest first
Backup back_up(const Game&, const Saves&, const std::wstring& profile = L"Saved");
// Refuses while the game runs. Returns the backup made of what was there before; its name is empty if there was nothing.
Backup restore(const Game&, const Saves&, const std::string& name);
} // namespace manager
