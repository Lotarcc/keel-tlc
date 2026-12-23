// The command line: takes the words apart, calls the manager, and words the answer for people or, with --json, for programs.
#pragma once
#include "backups.h"
#include "game.h"
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace manager {
struct World { // everything outside, so that tests can bring their own
    Places places;
    std::optional<fs::path> saves;                 // the folder that holds "Saved"; empty: this PC's
    std::function<bool(const std::string&)> ask{}; // a question for the person at the keyboard; missing: nobody there
};
struct Reply {
    int code = 0; // 0 fine, 1 a problem, 2 wrong usage
    std::string out, err;
};
Reply command_line(std::vector<std::wstring> args, World);
} // namespace manager
