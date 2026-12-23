// Function hooks through the engine's own dispatch points, plus raw detours.
//  - Script functions: the first bytecode instruction is swapped for an unused opcode that Keel handles, so every
//    route into the function (event, script call, delegate) is seen and the locals are already filled in.
//  - Native functions: UFunction::Func is swapped for a small per-function stub.
#pragma once
#include "engine.h"

namespace hooks {
struct Entry {
    uint64_t id;
    void* owner;
    KeelHookFn pre, post;
    void* user;
    int priority;
};
// Runs one callback under the owner's crash guard. Set by the host.
extern void (*invoke)(const Entry&, KeelHookFn, KeelCall*);

bool init(std::string& why);
// Game thread. Binds now if the function is loaded, otherwise when it appears.
void add(Entry e, const ue::FuncSpec& spec, int flags);
bool remove(uint64_t id);
void remove_owner(void* owner);
void maintain(int budget); // every tick: binds waiting hooks, notices unloaded/reloaded functions
std::string describe();
std::string conflicts(); // functions that more than one mod hooks
// hooked functions currently on the game thread's stack; mods must not be reloaded while > 0
extern int depth;

ue::FProperty* arg(KeelCall*, int index, std::string_view name, void** address);

// Raw code detours. Detours on one address chain; the newest runs first.
bool detour(void* owner, void* target, void* replacement, void** original, std::string& why);
bool has_detours(void* owner);
} // namespace hooks
