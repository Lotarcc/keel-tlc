// Looks for the usual reasons why mods do not work, and says what to do. Changes nothing.
#pragma once
#include "mods.h"
#include <string>
#include <vector>

namespace manager {
struct Check {
    std::string name, result, text, fix; // result: ok, warning or problem
};
std::vector<Check> doctor(const Game&);
} // namespace manager
