// Mods written in Lua: a main.lua in the mod's folder. Every mod has a Lua of its own, with a table 'keel' that offers what
// keel.hpp offers to C++ mods. Written against keel_api.h only, like a mod. Game thread.
#pragma once
#include "keel/keel_api.h"
#include <string>

namespace script {
// Runs dir\main.lua. False with a message for the author if it cannot be read, has a mistake or fails; nothing of it is
// left behind then. A version of the mod that is still running is replaced, unless the new one does not even compile.
bool load(KeelMod*, const KeelApi*, const std::wstring& dir, std::string& error);
// Is main.lua there, and free of mistakes that keep it from being compiled? Runs nothing.
bool check(const KeelApi*, const std::wstring& dir, std::string& error);
// Calls what the mod gave to keel.on_unload, removes its callbacks and frees its memory. Fine for a mod that crashed or
// was never loaded, and while one of its callbacks is running: that one is ended as soon as the game returns to it.
void unload(KeelMod*);
} // namespace script
