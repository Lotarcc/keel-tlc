// What a mod says about itself in mod.ini, and which mods can run together in which order. No game needed, so it is tested offline.
#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manifest {
// Semantic version: 1.2.3, 1.2 or 1, optionally with -beta.1 behind it. A leading v and +build are ignored.
struct Version {
    int part[3]{};
    std::string pre;
};
std::optional<Version> parse_version(std::string_view);
int compare(const Version&, const Version&); // -1, 0, 1
std::string str(const Version&);

// "other-mod >= 1.2 < 2", or just "other-mod" for any version.
struct Need {
    std::string id;
    struct Limit {
        std::string op;
        Version v;
    };
    std::vector<Limit> limits;
};
std::optional<Need> parse_need(std::string_view);
bool meets(const Version&, const Need&);
std::string str(const Need&);

struct Manifest {
    std::string id; // the folder name
    std::string name, version, author, about, homepage, license;
    int priority = 100;                // lower loads first
    std::vector<Need> needs, clashes;  // must be there; must not be there
    std::vector<std::string> after;    // load behind these if they are there
    std::vector<std::string> actors;   // Blueprint actors to spawn in every world: /Game/Dir/BP_X.BP_X_C
    std::string keel;                  // oldest loader it works with
    std::string update;                // where new versions are: github:owner/repo, nexus:123
    std::vector<std::string> problems; // mistakes in the file, for the author
};
Manifest read(std::string_view ini, std::string_view id);

struct Candidate {
    const Manifest* mod;
    bool on;
};
// order: indices of the mods that can run, first to load first. blocked[i]: why mod i cannot, empty if it can or is off.
struct Plan {
    std::vector<size_t> order;
    std::vector<std::string> blocked;
};
Plan resolve(const std::vector<Candidate>&, const Version& keel);
} // namespace manifest
