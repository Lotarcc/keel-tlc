// Backups of the player's saves. Plain file work: used by the loader at every start and by the manager.
#pragma once
#include <set>
#include <string>

namespace saves {
struct Copy {
    std::string name;   // of the copy that has the present saves; empty: there are no saves
    bool fresh = false; // made or set apart just now
};
// Copies the saves to to\\<stamp> unless that state is already there. Keeps the last <count>, and apart from those the
// last <count> from before a mod went away: mods are the ones that will run now, set_mods() recorded the last ones that
// did. Folders with any other name are the player's and are left alone.
Copy backup(const std::wstring& from, const std::wstring& to, const std::set<std::string>& mods,
    const std::string& stamp, int count = 5);
void set_mods(const std::wstring& to, const std::set<std::string>& mods); // these run now
bool had_mods(const std::wstring& to);                                    // did any run the last time?
std::string set_apart(const std::wstring& to, const std::wstring& name);  // from the ordinary copies; the new name

std::wstring profile(const wchar_t* command_line);
std::wstring profile();                           // "Saved", or what the game was started with
std::wstring folder(const std::wstring& profile); // where the game keeps that profile's saves
std::string stamp();                              // "2026-12-23_18-05-59"
} // namespace saves
