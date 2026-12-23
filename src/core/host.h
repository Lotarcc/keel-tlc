// The host: mods, their lifecycle, events and the crash guard around everything they do.
#pragma once
#include "engine.h"
#include "manifest.h"
#include "settings.h"
#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct KeelMod {
    std::string name; // its id, the folder name
    std::string dir_utf8, data_utf8, problem;
    manifest::Manifest info; // mod.ini
    std::wstring dir, dll, user_cfg;
    void* module = nullptr;
    int generation = 0;
    bool active = false;  // callbacks may run
    bool faulted = false; // crashed: its DLL stays mapped, only a fresh copy is ever loaded
    bool has_dll = false, has_script = false, has_content = false, has_paks = false;
    // in this session; these cannot be taken out again without a restart
    bool content_on = false, paks_on = false;
    bool content_old = false; // what is in the game came from an earlier copy of its folder
    bool cleanup = false;     // remove its hooks/events at the next safe point
    // keel_mod_load succeeded and keel_mod_unload has not run yet
    bool loaded = false;
    // another thread may be inside its code at any time, so its DLL is never freed
    bool detoured = false;
    bool blocked = false;                  // something it needs is missing; problem says what
    uint64_t code_time = 0, seen_time = 0; // of the DLL or the newest script: loaded, and last looked at
    uint64_t info_time = 0;                // of mod.ini
    uint64_t cfg_time = 0, retry_at = 0;   // newest of the setting files; when to try a locked DLL again
    int retries = 0;
    std::vector<settings::Setting> settings;     // settings.ini
    settings::Values defaults, user, cfg, state; // settings.ini + config.ini; keel\config; both together; remembered
    std::string last_error;                      // the last thing it logged as an error
    std::deque<uint64_t> errors;
    std::atomic<uint64_t> log_second = 0; // log() may be called from any thread
    std::atomic<int> log_count = 0;
    double spent = 0, sum = 0, worst = 0; // milliseconds: this frame, and since the last 'perf'

    bool has_code() const { return has_dll || has_script; }
};

namespace host {
extern std::wstring root; // ...\Win64\keel
const KeelApi* api();

// Runs f with crash protection on behalf of a mod. A crash stops the mod, not the game. False if it crashed.
bool guard(KeelMod* m, const char* what, void (*f)(void*), void* arg);
template <class F> bool guard(KeelMod* m, const char* what, F&& f) {
    return guard(m, what, [](void* p) { (*(std::remove_reference_t<F>*)p)(); }, (void*)&f);
}

// Names a mod in the crash record while Keel itself works on its behalf.
struct Blame {
    char old[64];
    explicit Blame(const std::string& mod);
    ~Blame();
};

// Steps of starting up, in the crash record: a game that dies during one of them is started more carefully next time.
void open_ledger();               // reads what the previous run was doing if it died
void starting(const char* phase); // nullptr: started, or given up
bool previous_start_failed();

struct Options {            // keel.ini
    bool developer = false; // reload DLLs when they change, and allow commands that change the game
    int save_backups = 5;
};
extern Options options;
void read_options();

void survey();          // which mods are there and may run
void back_up_saves();   // before anything else can go wrong
void prepare_content(); // before the engine looks for pak files
void start_mods();      // first tick
void tick(float dt);
std::string run_command(std::string_view line); // game thread
void start_pipe();
// What the tools show while the game is closed. phase: starting, running or stopped.
void write_status(const char* phase, const std::string& problem = {});
void stopped(const std::string& why); // Keel does nothing this time; tells the player once per game version
std::string game_build();

// For the Mods screen.
const std::vector<std::unique_ptr<KeelMod>>& all_mods(); // in load order
bool enabled(const KeelMod&);
bool running(const KeelMod&);
std::string set_enabled(KeelMod&, bool); // what went wrong, or nothing
bool needs_restart(const KeelMod&);
std::string status(const KeelMod&);
std::string set_setting(KeelMod&, const std::string& key, std::string value); // what went wrong, or nothing
void notify(const std::string& who, const std::string& text, float seconds);
} // namespace host
