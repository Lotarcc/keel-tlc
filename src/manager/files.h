// File work the manager needs in several places: safe names, trees, moving folders, starting a program and reading its answer.
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace manager {
namespace fs = std::filesystem;
// A sentence for the player. Everything the manager refuses or cannot do ends up as one of these.
struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
    std::vector<std::string> mods; // the mods in question, if a tool wants to ask about them
};

std::string text(const fs::path&); // UTF-8
bool same(std::string_view, std::string_view);
bool same(const std::wstring&, const std::wstring&);
bool plain(std::string_view); // ASCII only; Windows' own tar.exe cannot handle other file names

// Why a path from an archive must not be unpacked, or empty. Accepts / and \ between the parts.
std::string bad_path(std::string_view);
bool bad_name(std::wstring_view); // one part of a path
bool is_link(const fs::path&);    // symbolic link, junction or any other reparse point

struct Entry {
    fs::path path, rel;
    bool dir, link;
    uint64_t size;
};
// Everything below a folder, parents before children. Never goes through a link. Throws Error if more than max entries.
std::vector<Entry> tree(const fs::path&, size_t max = SIZE_MAX);
uint64_t size_of(const fs::path&);

bool move_folder(
    const fs::path& from, const fs::path& to); // tries for some seconds: a virus scanner lets go after a moment
void remove_tree(const fs::path&);             // a link is removed, not what it points to
void copy_tree(const fs::path& from, const fs::path& to, const std::function<bool(const Entry&)>& want = {});
void make_folder(const fs::path&);
bool can_write(const fs::path& folder);
std::vector<fs::path> children(const fs::path&, bool folders); // sorted

struct Answer {
    int code = -1;
    bool stopped = false; // by watch
    std::string out, err;
};
// Runs a program without a window and without input. watch is called every now and then; false stops the program.
Answer run(const fs::path& exe, const std::vector<std::wstring>& args, const fs::path& folder,
    const std::function<bool()>& watch = {});
fs::path tar(); // Windows' own; reads zip, 7z, rar and tar

// A folder that is gone again when this goes out of scope.
class Scratch {
public:
    fs::path dir;
    explicit Scratch(const fs::path& parent);
    ~Scratch();
    Scratch(const Scratch&) = delete;
};
fs::path temp_folder();
// Only one keelctl or manager at a time changes the mods of a game.
class Lock {
    void* file;

public:
    explicit Lock(const fs::path& root);
    ~Lock();
    Lock(const Lock&) = delete;
};
} // namespace manager
