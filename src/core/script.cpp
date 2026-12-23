// Lua mods: their memory, their time, what happens when something goes wrong, and their start and end.
#include "script.h"
#include "script_internal.h"
#include <algorithm>
#include <map>
#include <memory>
#include <stdexcept>

namespace script {
State* running;
Limits limits;
static std::map<KeelMod*, std::unique_ptr<State>> states;
static std::vector<std::unique_ptr<State>> leaving; // unloaded, but a callback of theirs has not returned yet

// ---------------------------------------------------------------- limits
State::~State() {
    if (heap) HeapDestroy(heap);
}
void State::pause() {
    if (!std::exchange(paused, true)) spent += GetTickCount64() - since;
}
void State::go_on(uint64_t in_game) {
    spent += in_game / 10;
    paused = false;
    since = GetTickCount64();
    deadline = since + (spent < limit ? limit - spent : 0);
}
bool State::over() {
    if (stop == Stop::No && GetTickCount64() >= deadline) stop = Stop::Time;
    return stop != Stop::No;
}
// Every thread has room for one pointer, and a new one starts with that of the main thread.
State& of(lua_State* L) { return *(State*)(*(uintptr_t*)lua_getextraspace(L) & ~(uintptr_t)1); }

static bool own_file(const lua_Debug& d) { return d.source && d.source[0] == '@'; }
static std::string place(lua_State* L) { // the innermost line of the mod's own files
    lua_Debug d;
    for (int i = 0; lua_getstack(L, i, &d); ++i)
        if (lua_getinfo(L, "Sl", &d) && own_file(d) && d.currentline > 0)
            return std::string(d.source + 1) + ":" + std::to_string(d.currentline) + ": ";
    return {};
}
static void note_stop(lua_State* L, State& s) {
    if (!s.stop_text.empty()) return;
    char seconds[32];
    snprintf(seconds, sizeof seconds, "%g second%s", s.limit / 1000.0, s.limit == 1000 ? "" : "s");
    s.stop_text =
        place(L) + (s.stop == Stop::Time       ? "this ran for more than " + std::string(seconds) + " and was stopped"
                       : s.stop == Stop::Crash ? "something this called crashed"
                                               : "the mod was switched off");
}
void raise_stop(lua_State* L) {
    note_stop(L, of(L));
    lua_pushlstring(L, of(L).stop_text.data(), of(L).stop_text.size());
    lua_error(L);
    throw 0; // not reached
}
static void on_count(lua_State* L, lua_Debug*) {
    enum { Every = 1000 };
    if (of(L).over()) {
        lua_sethook(L, on_count, LUA_MASKCOUNT, 1); // whatever catches the error gets no further than one instruction
        raise_stop(L);
    }
    if (lua_gethookcount(L) != Every) lua_sethook(L, on_count, LUA_MASKCOUNT, Every);
}
static void* allocate(void* user, void* old, size_t was, size_t now) {
    auto& s = *(State*)user;
    if (!old) {
        if (was == LUA_TSTRING && now > MaxText + 256) return nullptr;
        was = 0;
    }
    if (!now) {
        if (old) HeapFree(s.heap, 0, old);
        s.used -= was;
        return nullptr;
    }
    if (now > was) {
        if (s.used - was + now > MaxMemory) return nullptr;
        if (now > (1 << 20) && running == &s && s.over()) return nullptr; // copying big texts takes time, too
    }
    void* p = old ? HeapReAlloc(s.heap, 0, old, now) : HeapAlloc(s.heap, 0, now);
    if (!p) return now <= was ? old : nullptr;
    s.used = s.used - was + now;
    return p;
}

// ---------------------------------------------------------------- errors
int on_error(lua_State* L) {
    auto& s = of(L);
    if (s.stop != Stop::No) {
        note_stop(L, s);
        lua_pushlstring(L, s.stop_text.data(), s.stop_text.size());
        return 1;
    }
    size_t n;
    if (lua_type(L, 1) != LUA_TSTRING && !luaL_callmeta(L, 1, "__tostring"))
        lua_pushfstring(L, "the script raised an error that is a %s", luaL_typename(L, 1));
    else if (lua_gettop(L) == 1)
        lua_pushvalue(L, 1);
    const char* m = lua_tolstring(L, -1, &n);
    std::string msg = m ? std::string(m, n) : "the script raised an error without a text";
    if (msg.size() > 4000) msg.resize(4000), msg += "...";
    std::string trace;
    int lines = 0;
    lua_Debug d;
    for (int i = 1; lua_getstack(L, i, &d) && lines < 10; ++i) {
        if (!lua_getinfo(L, "Sln", &d) || !own_file(d) || d.currentline <= 0) continue;
        trace += "\n    " + std::string(d.source + 1) + ":" + std::to_string(d.currentline) + ": in " +
                 (d.name              ? "'" + std::string(d.name) + "'"
                     : *d.what == 'm' ? std::string("the file itself")
                                      : "the function from line " + std::to_string(d.linedefined));
        ++lines;
    }
    if (lines > 1 || (lines && msg.find(".lua:") == msg.npos)) msg += trace; // one line alone repeats the message
    lua_pushlstring(L, msg.data(), msg.size());
    return 1;
}

// ---------------------------------------------------------------- running
static void destroy(State* s) {
    std::erase_if(leaving, [&](auto& x) { return x.get() == s; });
}
struct Outer { // what goes on when a callback has returned
    State* running;
    bool paused;
};
static void leave(State* s, Outer before, bool crashed) {
    s->hooked[--s->depth].call = nullptr;
    s->pause();
    if (!before.paused) s->go_on();
    if (crashed) s->stop = Stop::Crash;
    running = before.running;
    if (!s->depth && s->doomed) destroy(s);
}
static int fenced(State* s, Outer before, lua_State* L) {
    int r = -1;
    __try {
        r = lua_pcall(L, 1, 0, 1);
    } __finally { // also when the game crashed below this, which the host catches further up
        if (AbnormalTermination()) leave(s, before, true);
    }
    return r;
}
bool run(State& s, lua_CFunction body, void* arg, std::string& error) {
    error.clear();
    if (s.stop == Stop::Crash || s.doomed) return false;
    if (s.depth == MaxDepth) {
        error = "too many callbacks are waiting for each other; a hook may be causing itself";
        return false;
    }
    if (!s.depth) {
        s.stop = Stop::No;
        s.stop_text.clear();
        s.spent = 0;
        s.limit = s.loading ? limits.load : limits.call;
    }
    auto L = s.thread[s.depth++];
    Outer before{std::exchange(running, &s), s.paused};
    s.pause();
    s.go_on();
    lua_settop(L, 0);
    lua_pushcfunction(L, on_error);
    lua_pushcfunction(L, body);
    lua_pushlightuserdata(L, arg);
    int r = fenced(&s, before, L);
    if (r != LUA_OK) {
        size_t n = 0;
        const char* m = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &n) : nullptr;
        if (s.stop != Stop::No) note_stop(L, s);
        error = s.stop != Stop::No ? s.stop_text
                : r == LUA_ERRMEM  ? "not enough memory; a script may use 256 MB, and 16 MB for one text"
                : m                ? std::string(m, n)
                                   : "an error that could not be described";
    }
    if (s.stop != Stop::Crash) lua_settop(L, 0);
    leave(&s, before, false);
    return r == LUA_OK;
}

// ---------------------------------------------------------------- start and end
static int start(lua_State* L) {
    auto& s = *(State*)lua_touserdata(L, 1);
    open_sandbox(L);
    open_values(L);
    open_keel(L);
    lua_setglobal(L, "keel");
    for (auto& t : s.thread) { // for ever: they stay in the registry
        t = lua_newthread(L);
        luaL_ref(L, LUA_REGISTRYINDEX);
    }
    return 0;
}
static int panic(
    lua_State* L) { // cannot happen: everything runs protected. If it does, it is a crash of this mod only.
    throw std::runtime_error(lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "Lua panicked");
}
struct Main {
    std::string text;
    bool only_compile = false;
};
static int run_main(lua_State* L) {
    auto& m = *(Main*)lua_touserdata(L, 1);
    compile(L, m.text, "main.lua");
    if (!m.only_compile) lua_call(L, 0, 0);
    return 0;
}
void forget(State&); // script_api.cpp: its callbacks

// A fresh Lua with the mod's main.lua compiled in it once, or nothing and the reason.
static std::unique_ptr<State> prepare(
    KeelMod* mod, const KeelApi* api, const std::wstring& dir, Main& main, std::string& error) {
    auto s = std::make_unique<State>();
    s->mod = mod;
    s->api = api;
    s->dir = dir;
    std::string why;
    if (!read_file(*s, "main.lua", main.text, why)) return error = "main.lua " + why, nullptr;
    s->heap = HeapCreate(0, 0, 0);
    s->loading = true;
    s->limit = limits.load;
    s->go_on(); // the libraries are opened before anything runs through run()
    auto L = s->heap ? lua_newstate(allocate, s.get()) : nullptr;
    if (!L) return error = "not enough memory to start Lua", nullptr;
    lua_atpanic(L, panic);
    *(State**)lua_getextraspace(L) = s.get();
    lua_sethook(L, on_count, LUA_MASKCOUNT, 1000); // threads inherit it
    lua_pushcfunction(L, start);
    lua_pushlightuserdata(L, s.get());
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
        error =
            std::string("Lua could not be started: ") + (lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "?");
        return nullptr;
    }
    s->pause();
    main.only_compile = true;
    if (!run(*s, run_main, &main, error)) return nullptr;
    main.only_compile = false;
    return s;
}
bool check(const KeelApi* api, const std::wstring& dir, std::string& error) {
    Main main;
    error.clear();
    return prepare(nullptr, api, dir, main, error) != nullptr;
}
bool load(KeelMod* mod, const KeelApi* api, const std::wstring& dir, std::string& error) {
    Main main;
    error.clear();
    auto s = prepare(mod, api, dir, main, error);
    if (!s) return false; // a slip of the pen leaves the old version running
    unload(mod);
    // From here on it is on the list, so that unload() finds it should the script crash the game's code now.
    auto p = s.get();
    states[mod] = std::move(s);
    if (run(*p, run_main, &main, error)) return p->loading = false, true;
    auto i = states.find(mod);
    if (i == states.end() || i->second.get() != p) return error = "the mod was switched off while it started", false;
    forget(*p);
    states.erase(i);
    return false;
}
static int say_goodbye(lua_State* L) {
    lua_rawgeti(L, LUA_REGISTRYINDEX, *(int*)lua_touserdata(L, 1));
    lua_call(L, 0, 0);
    return 0;
}
void unload(KeelMod* mod) {
    auto i = states.find(mod);
    if (i == states.end()) return;
    auto p = i->second.get();
    if (!p->loading)
        while (!p->goodbyes.empty() && p->stop != Stop::Crash) { // the last things first
            int f = p->goodbyes.back();
            p->goodbyes.pop_back();
            std::string why;
            if (!run(*p, say_goodbye, &f, why)) p->api->log(mod, KEEL_LOG_ERROR, ("on_unload: " + why).c_str());
            if (p->stop == Stop::Time) p->goodbyes.clear(); // one second is enough
        }
    i = states.find(mod); // the script may have done anything
    if (i == states.end() || i->second.get() != p) return;
    forget(*p);
    auto s = std::move(i->second);
    states.erase(i);
    s->doomed = true;
    if (s->stop == Stop::No) s->stop = Stop::Off;
    leaving.push_back(std::move(s));
    if (!p->depth) destroy(p);
}
} // namespace script
