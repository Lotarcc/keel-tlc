// Shared between the parts of the host. Everything here belongs to the game thread.
#pragma once
#include "host.h"
#include <windows.h>

namespace host {
enum Kind { Tick, World, Config, Key, Timer, Command, Save };
struct Sub {
    uint64_t id;
    KeelMod* mod;
    Kind kind;
    void* fn;
    void* user;
    int vk = 0, modifiers = 0, stage = 0;
    double due = 0;
    std::string name, help;
    bool dead = false;
};
extern std::vector<std::unique_ptr<Sub>> subs;
extern std::vector<std::unique_ptr<KeelMod>> mods;
extern std::map<std::string, std::string> disabled; // name -> reason, kept on disk
extern bool safe_mode;
extern uint64_t next_id;
extern double now_s; // game time
extern KeelObj cur_world;

bool on_game(KeelMod*, const char* function);
uint64_t subscribe(KeelMod*, Kind, void* fn, void* user, Sub = {});
void post(KeelMod*, KeelEventFn, void* user);                    // any thread
template <class F> void each(Kind k, const char* what, F call) { // callbacks may add or remove subscriptions
    for (size_t i = 0, n = subs.size(); i < n; ++i) {
        Sub* s = subs[i].get();
        if (s->kind == k && !s->dead && s->mod->active) guard(s->mod, what, [&] { call(*s); });
    }
}

KeelMod* find_mod(std::string_view name);
bool load(KeelMod*); // or reload
bool keep(KeelMod*, KeelObj);
void release(KeelMod*, const KeelObj* only);
void own(KeelMod*, KeelObj);
bool disown(KeelMod*, KeelObj); // an empty one: all of them
ue::TArray<ue::UObject*>* reference_list(ue::FProperty** prop);

struct Shared { // what a mod offers to others
    KeelMod* mod;
    int version;
    const void* table;
};
extern std::map<std::string, Shared> shared;

struct FrameImpl { // an outgoing call
    KeelObj object, function;
    ue::UFunction* f;
    uint8_t* mem;
};
bool is_param(const ue::FProperty*);
std::string full_type(ue::FProperty*); // with the struct, class or element type

void count_frame();
std::string describe_costs();
void answer_requests(); // from the command pipe
void log(int level, const std::string&);
uint64_t file_time(const std::wstring&);
} // namespace host
