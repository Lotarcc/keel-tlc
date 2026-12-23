// Looks at a mod's folder without running anything of it: can it work, and did its author forget something.
#pragma once
#include "files.h"
#include "manifest.h"
#include <string>
#include <vector>

namespace manager {
struct Finding {
    enum Level {
        Note,    // worth knowing
        Mistake, // the author should fix it, the rest of the mod still works
        Useless  // the mod cannot work; it is not installed
    } level;
    std::string text;
};
struct Contents { // what a mod's folder has in it
    std::string id;
    manifest::Manifest info;
    std::string game; // newest game build the author tested
    bool code = false, script = false, content = false, paks = false;
    int settings = 0;
    bool anything() const { return code || script || content || paks; }
};
bool usable_id(std::string_view);
Contents look(const fs::path& folder, const std::string& id);
std::vector<Finding> check(const fs::path& folder, const std::string& id);
// The folder of a C++ mod's source, or what its build made of it: build\mods\<Id>, see sdk/cmake.
fs::path finished(const fs::path& folder, const std::string& id);
bool has(const std::vector<Finding>&, Finding::Level at_least);

struct Dll {
    bool readable = false, x64 = false;
    std::vector<std::string> exports, imports; // names; lower case for the imported DLLs
    bool keel_mod() const;
};
Dll read_dll(const fs::path&);
// Bytes of a string as a program would hold it, ASCII or UTF-16. Tells Keel's own files from those of other tools.
bool mentions(const fs::path& file, std::string_view);
} // namespace manager
