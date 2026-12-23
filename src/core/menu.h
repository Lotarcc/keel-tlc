// The Mods page in the game's main menu, and short messages on the screen while playing.
#pragma once
#include <string>
namespace menu {
void start();
void tick(double now);
void notify(const std::string& who, const std::string& text, float seconds);
} // namespace menu
