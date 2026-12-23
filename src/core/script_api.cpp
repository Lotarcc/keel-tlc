// The table 'keel' of Lua mods. Names and meaning are those of keel.hpp.
#include "script_internal.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace script {
int log_info(lua_State*);
int log_warn(lua_State*);
void add_files(lua_State*);

static std::string string_of(const KeelApi* api, int (*f)(KeelObj, char*, int), KeelObj o) {
    return text([&](char* b, int n) { return f(o, b, n); });
}
static void push(lua_State* L, const std::string& s) { lua_pushlstring(L, s.data(), s.size()); }

// ---------------------------------------------------------------- callbacks
struct Slot { // one callback, or the two of a hook
    State* s;
    std::string name; // for messages: hook BP_X_C.Use
    int before = LUA_NOREF, after = LUA_NOREF;
    uint64_t handle = 0; // Keel's own number for it
    float every = 0, left = 0;
    KeelObj world{};
};
// Keel gets the number of a slot, not its address: a call that comes too late finds nothing instead of freed memory.
static std::unordered_map<uintptr_t, Slot> slots;
static uintptr_t last_slot;

static void drop(uintptr_t id) {
    auto i = slots.find(id);
    if (i == slots.end()) return;
    auto x = std::move(i->second);
    slots.erase(i);
    --x.s->slots;
    if (x.handle) x.s->api->remove(x.s->mod, x.handle);
    if (x.s->stop == Stop::Crash) return; // its Lua is not touched any more
    for (int f : {x.before, x.after}) luaL_unref(x.s->thread[0], LUA_REGISTRYINDEX, f);
}
void forget(State& s) {
    std::vector<uintptr_t> mine;
    for (auto& [id, x] : slots)
        if (x.s == &s) mine.push_back(id);
    for (auto id : mine)
        if (auto n = slots.extract(id); n.mapped().handle) s.api->remove(s.mod, n.mapped().handle);
}
// Keeps the function at index f (and g), then lets add(user) register it. Returns the slot's number to the script.
template <class F> static int subscribe(lua_State* L, std::string name, int f, int g, F add) {
    auto& s = of(L);
    if (s.slots >= MaxSlots)
        return luaL_error(L, "this mod has %d callbacks waiting already; are they made in a loop?", (int)MaxSlots);
    int refs[2]{LUA_NOREF, LUA_NOREF};
    for (int k = 0; k < 2; ++k)
        if (int i = k ? g : f; i && !lua_isnoneornil(L, i))
            lua_pushvalue(L, i), refs[k] = luaL_ref(L, LUA_REGISTRYINDEX);
    auto id = ++last_slot;
    auto& x = slots[id];
    x.s = &s, x.name = std::move(name), x.before = refs[0], x.after = refs[1];
    ++s.slots;
    x.handle = add(x, (void*)id);
    if (!x.handle) {
        drop(id);
        return luaL_error(L, "Keel did not accept this; the log says why");
    }
    lua_pushinteger(L, (lua_Integer)id);
    return 1;
}
struct Job {
    int function;
    int (*arguments)(lua_State*, void*);
    void (*result)(lua_State*, void*);
    void* data;
    uintptr_t once; // a slot that is over as soon as its function starts
};
static int do_job(lua_State* L) {
    auto& j = *(Job*)lua_touserdata(L, 1);
    lua_rawgeti(L, LUA_REGISTRYINDEX, j.function);
    if (j.once) drop(j.once);
    int n = j.arguments ? j.arguments(L, j.data) : 0;
    lua_call(L, n, 1);
    if (j.result) j.result(L, j.data);
    return 0;
}
// False if the script failed; that is reported already.
static bool fire(void* user, bool after = false, int (*arguments)(lua_State*, void*) = nullptr, void* data = nullptr,
    void (*result)(lua_State*, void*) = nullptr, bool once = false) {
    auto id = (uintptr_t)user;
    auto i = slots.find(id);
    if (i == slots.end()) return false;
    auto& x = i->second;
    auto& s = *x.s;
    auto api = s.api;
    auto mod = s.mod;
    auto name = x.name;
    Job j{after ? x.after : x.before, arguments, result, data, once ? id : 0};
    if (j.function == LUA_NOREF) return true;
    std::string why;
    if (run(s, do_job, &j, why)) return true;
    if (why.empty()) return false;
    // s may be gone by now if the mod was switched off meanwhile; then its slots are, too
    // A command is only called when somebody asks for it, so that may try again.
    if (slots.contains(id) && s.stop == Stop::Time && !s.depth && !name.starts_with("command ")) {
        drop(id);
        why += "\n    It will not be called again until the mod is reloaded.";
    }
    api->error(mod, (name + ": " + why).c_str());
    return false;
}
static void on_event(void* user) { fire(user); }
static void on_timer(void* user) { fire(user, false, nullptr, nullptr, nullptr, true); }
static int push_dt(lua_State* L, void* d) { return lua_pushnumber(L, *(float*)d), 1; }
static int push_world(lua_State* L, void* d) { return push_object(L, *(KeelObj*)d), 1; }
static void on_tick(void* user, float dt) { fire(user, false, push_dt, &dt); }
static void on_world(void* user, KeelObj w) { fire(user, false, push_world, &w); }
static void on_every(void* user, float dt) {
    auto i = slots.find((uintptr_t)user);
    if (i == slots.end()) return;
    auto& x = i->second;
    if ((x.left -= dt) > 0) return;
    x.left = (std::max)(x.left + x.every, 0.f);
    fire(user);
}
static int push_hook(lua_State* L, void* c) { return push_call(L, (KeelCall*)c), 1; }
static void on_hook(void* user, KeelCall* c) { fire(user, c->post != 0, push_hook, c); }

// ---------------------------------------------------------------- the world and the player
static KeelObj from_statics(const KeelApi* api, const char* function) { // GetPlayerPawn, GetPlayerController
    auto w = api->world();
    if (!api->alive(w)) return {};
    Frame f(api, api->class_default("GameplayStatics"), function);
    void* a;
    if (!f.f || !api->call_param(f.f, 0, &a)) return {};
    *(void**)a = w.ptr;
    if (!api->call_invoke(f.f) || !api->call_param(f.f, -1, &a)) return {};
    return api->wrap(*(void**)a);
}
static void on_ready(void* user, float) {
    auto i = slots.find((uintptr_t)user);
    if (i == slots.end()) return;
    auto api = i->second.s->api;
    auto w = api->world();
    auto& seen = i->second.world;
    if (!api->alive(w) || (w.ptr == seen.ptr && w.index == seen.index && w.name_num == seen.name_num)) return;
    if (!api->alive(from_statics(api, "GetPlayerPawn"))) return;
    if ((i = slots.find((uintptr_t)user)) == slots.end()) return; // the game ran in between
    i->second.world = w;
    fire(user);
}

// ---------------------------------------------------------------- events
static int function_at(lua_State* L, int i) { return luaL_checktype(L, i, LUA_TFUNCTION), i; }
static int k_on_tick(lua_State* L) {
    return subscribe(
        L, "on_tick", function_at(L, 1), 0, [](Slot& x, void* u) { return x.s->api->on_tick(x.s->mod, on_tick, u); });
}
static int k_on_ready(lua_State* L) {
    return subscribe(
        L, "on_ready", function_at(L, 1), 0, [](Slot& x, void* u) { return x.s->api->on_tick(x.s->mod, on_ready, u); });
}
static int k_on_world(lua_State* L) {
    return subscribe(L, "on_world", function_at(L, 1), 0,
        [](Slot& x, void* u) { return x.s->api->on_world(x.s->mod, on_world, u); });
}
static int k_on_config(lua_State* L) {
    return subscribe(L, "on_config", function_at(L, 1), 0,
        [](Slot& x, void* u) { return x.s->api->on_config(x.s->mod, on_event, u); });
}
template <int Stage> static int k_on_save(lua_State* L) {
    return subscribe(L, Stage == KEEL_SAVE_BEGIN ? "before_save" : "after_save", function_at(L, 1), 0,
        [](Slot& x, void* u) { return x.s->api->on_save(x.s->mod, Stage, on_event, u); });
}
static float seconds_at(lua_State* L, int i) {
    auto t = luaL_checknumber(L, i);
    if (!(t >= 0 && t < 1e9)) luaL_argerror(L, i, "seconds, 0 or more");
    return (float)t;
}
static int k_after(lua_State* L) {
    float t = seconds_at(L, 1);
    return subscribe(
        L, "after", function_at(L, 2), 0, [t](Slot& x, void* u) { return x.s->api->after(x.s->mod, t, on_timer, u); });
}
static int k_next_frame(lua_State* L) {
    return subscribe(L, "next_frame", function_at(L, 1), 0,
        [](Slot& x, void* u) { return x.s->api->after(x.s->mod, 0, on_timer, u); });
}
static int k_every(lua_State* L) {
    float t = seconds_at(L, 1);
    return subscribe(L, "every", function_at(L, 2), 0, [t](Slot& x, void* u) {
        x.every = x.left = t;
        return x.s->api->on_tick(x.s->mod, on_every, u);
    });
}
static int k_hook(lua_State* L) {
    std::string name = check_text(L, 1);
    if (!lua_isnoneornil(L, 2) || lua_isnoneornil(L, 3)) function_at(L, 2);
    if (!lua_isnoneornil(L, 3)) function_at(L, 3);
    auto dot = name.find_last_of(".:");
    if (dot == name.npos || !dot || dot + 1 == name.size())
        return luaL_argerror(
            L, 1, "write the function as Class.Function, such as \"Character.Jump\", or as a full path");
    note_name(L, name);
    bool before = !lua_isnoneornil(L, 2), after = !lua_isnoneornil(L, 3);
    return subscribe(L, "hook " + name, 2, 3, [&](Slot& x, void* u) {
        return x.s->api->hook(x.s->mod, name.c_str(), before ? on_hook : nullptr, after ? on_hook : nullptr, u, 0);
    });
}
static int k_hook_after(lua_State* L) {
    luaL_checkany(L, 1);
    function_at(L, 2);
    lua_settop(L, 2);
    lua_pushnil(L);
    lua_insert(L, 2);
    return k_hook(L);
}
static int k_command(lua_State* L) {
    std::string name = check_text(L, 1), help = check_text(L, 2);
    function_at(L, 3);
    if (name.empty() || name.find_first_of(" \t\r\n\"") != name.npos)
        return luaL_argerror(L, 1, "a command is one word");
    return subscribe(L, "command " + name, 3, 0, [&](Slot& x, void* u) {
        return x.s->api->command(
            x.s->mod, name.c_str(), help.c_str(),
            [](void* user, const char* args, void (*print)(void*, const char*), void* out) {
                struct Data {
                    const char* args;
                    std::string answer;
                } d{args ? args : "", {}};
                bool ok = fire(
                    user, false, [](lua_State* s, void* p) { return lua_pushstring(s, ((Data*)p)->args), 1; }, &d,
                    [](lua_State* s, void* p) {
                        if (!lua_isnil(s, -1)) ((Data*)p)->answer = luaL_tolstring(s, -1, nullptr);
                    });
                if (!ok)
                    print(out, "the command failed; the log says why");
                else if (!d.answer.empty())
                    print(out, d.answer.c_str());
            },
            u);
    });
}
static int k_remove(lua_State* L) {
    if (lua_isnoneornil(L, 1)) return 0;
    auto id = (uintptr_t)luaL_checkinteger(L, 1);
    if (auto i = slots.find(id); i != slots.end() && i->second.s == &of(L)) drop(id);
    return 0;
}
static int k_on_unload(lua_State* L) {
    function_at(L, 1);
    auto& s = of(L);
    if (s.goodbyes.size() >= MaxSlots) return luaL_error(L, "too many functions for on_unload");
    lua_settop(L, 1);
    s.goodbyes.push_back(luaL_ref(L, LUA_REGISTRYINDEX));
    return 0;
}

// ---------------------------------------------------------------- keys
static const std::map<std::string, int>& keys() { // by the names Unreal uses, as in settings.ini
    static const std::map<std::string, int> all = [] {
        std::map<std::string, int> m = {{"LeftMouseButton", 0x01}, {"RightMouseButton", 0x02},
            {"MiddleMouseButton", 0x04}, {"ThumbMouseButton", 0x05}, {"ThumbMouseButton2", 0x06}, {"BackSpace", 0x08},
            {"Tab", 0x09}, {"Enter", 0x0D}, {"Pause", 0x13}, {"CapsLock", 0x14}, {"Escape", 0x1B}, {"SpaceBar", 0x20},
            {"PageUp", 0x21}, {"PageDown", 0x22}, {"End", 0x23}, {"Home", 0x24}, {"Left", 0x25}, {"Up", 0x26},
            {"Right", 0x27}, {"Down", 0x28}, {"Insert", 0x2D}, {"Delete", 0x2E}, {"Multiply", 0x6A}, {"Add", 0x6B},
            {"Subtract", 0x6D}, {"Decimal", 0x6E}, {"Divide", 0x6F}, {"NumLock", 0x90}, {"ScrollLock", 0x91},
            {"LeftShift", 0xA0}, {"RightShift", 0xA1}, {"LeftControl", 0xA2}, {"RightControl", 0xA3}, {"LeftAlt", 0xA4},
            {"RightAlt", 0xA5}, {"Semicolon", 0xBA}, {"Equals", 0xBB}, {"Comma", 0xBC}, {"Hyphen", 0xBD},
            {"Period", 0xBE}, {"Slash", 0xBF}, {"Tilde", 0xC0}, {"LeftBracket", 0xDB}, {"Backslash", 0xDC},
            {"RightBracket", 0xDD}, {"Apostrophe", 0xDE}};
        const char* digits[] = {"Zero", "One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight", "Nine"};
        for (int i = 0; i < 10; ++i) {
            m[digits[i]] = m[std::to_string(i)] = '0' + i;
            m[std::string("NumPad") + digits[i]] = 0x60 + i;
        }
        for (char c = 'A'; c <= 'Z'; ++c) m[std::string(1, c)] = c;
        for (int i = 1; i <= 24; ++i) m["F" + std::to_string(i)] = 0x6F + i;
        m["MouseScrollUp"] = KEEL_KEY_WHEEL_UP, m["MouseScrollDown"] = KEEL_KEY_WHEEL_DOWN;
        return m;
    }();
    return all;
}
static int key_at(lua_State* L, int i) {
    if (lua_isinteger(L, i)) { // a Windows key code
        auto n = lua_tointeger(L, i);
        if (n < 1 || n > 254) luaL_argerror(L, i, "a key code is from 1 to 254");
        return (int)n;
    }
    std::string s = check_text(L, i);
    std::vector<std::string> names;
    for (auto& [n, code] : keys()) {
        if (!_stricmp(n.c_str(), s.c_str())) return code;
        names.push_back(n);
    }
    luaL_argerror(L, i, lua_pushfstring(L, "there is no key '%s'.%s", s.c_str(), suggest(names, s).c_str()));
    return 0;
}
static int k_on_key(lua_State* L) {
    // a player can leave a key setting empty: then there is nothing to wait for
    std::string name = lua_type(L, 1) == LUA_TSTRING ? check_text(L, 1) : "";
    function_at(L, 2);
    if (lua_type(L, 1) == LUA_TSTRING && (name.empty() || name == "None")) return 0;
    int key = key_at(L, 1), modifiers = 0;
    std::string with = lua_isnoneornil(L, 3) ? "" : check_text(L, 3);
    for (size_t at = 0; at < with.size();) {
        auto end = (std::min)(with.find('+', at), with.size());
        auto m = with.substr(at, end - at);
        std::transform(m.begin(), m.end(), m.begin(), [](unsigned char c) { return (char)tolower(c); });
        if (m == "ctrl")
            modifiers |= KEEL_MOD_CTRL;
        else if (m == "shift")
            modifiers |= KEEL_MOD_SHIFT;
        else if (m == "alt")
            modifiers |= KEEL_MOD_ALT;
        else
            return luaL_argerror(L, 3, "ctrl, shift and alt, joined with +, such as \"ctrl+shift\"");
        at = end + 1;
    }
    return subscribe(L, "on_key " + (name.empty() ? std::to_string(key) : name), 2, 0,
        [&](Slot& x, void* u) { return x.s->api->on_key(x.s->mod, key, modifiers, on_event, u); });
}

// ---------------------------------------------------------------- objects
// Classes are known by their short name. A path or the class itself is fine, too.
static std::string class_at(lua_State* L, int i) {
    if (to_object(L, i)) return string_of(of(L).api, of(L).api->obj_name, check_object(L, i));
    if (lua_type(L, i) != LUA_TSTRING) luaL_typeerror(L, i, "class name");
    std::string s = check_text(L, i);
    if (auto p = s.find_last_of("./"); p != s.npos) s = s.substr(p + 1);
    if (s.empty()) luaL_argerror(L, i, "the name of a class, such as \"Character\" or \"BP_Lamp_C\"");
    return s;
}
static int k_find(lua_State* L) {
    std::string p = check_text(L, 1);
    auto o = p.empty() ? KeelObj{} : of(L).api->find(p.c_str());
    if (!o.ptr) note_name(L, p);
    push_object(L, o);
    return 1;
}
static int k_find_first(lua_State* L) {
    auto c = class_at(L, 1);
    auto o = of(L).api->find_first(c.c_str());
    if (!o.ptr) note_name(L, c);
    push_object(L, o);
    return 1;
}
static int k_find_all(lua_State* L) {
    auto api = of(L).api;
    auto c = class_at(L, 1);
    std::vector<KeelObj> v(256);
    int n = api->find_all(c.c_str(), v.data(), (int)v.size());
    if (n > (int)v.size()) {
        v.resize(n);
        n = (std::min)(n, api->find_all(c.c_str(), v.data(), n));
    }
    if (!n) note_name(L, c);
    lua_createtable(L, n, 0);
    for (int i = 0; i < n; ++i) {
        push_object(L, v[i]);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}
static KeelObj keep(lua_State* L, KeelObj o) {
    if (o.ptr && !of(L).api->keep(of(L).mod, o))
        luaL_error(L, "%s cannot be kept loaded", object_text(of(L).api, o).c_str());
    return o;
}
static KeelObj load_asset(lua_State* L, const std::string& path) {
    auto& s = of(L);
    Frame f(s.api, s.api->class_default("KismetSystemLibrary"), "LoadAsset_Blocking");
    void* a = nullptr;
    auto p = f.f ? s.api->call_param(f.f, 0, &a) : nullptr;
    if (!p || !s.api->text_set(p, a, path.c_str())) luaL_error(L, "assets cannot be loaded now");
    InGame game(s);
    bool ok = s.api->call_invoke(f.f);
    game.done(L);
    auto o = ok && s.api->call_param(f.f, -1, &a) ? s.api->wrap(*(void**)a) : KeelObj{};
    if (!o.ptr) note_name(L, path);
    return keep(L, o);
}
static int k_load(lua_State* L) {
    std::string p = check_text(L, 1);
    if (!p.starts_with('/')) return luaL_argerror(L, 1, "a full path, such as /Game/Dir/BP_Lamp.BP_Lamp_C");
    push_object(L, load_asset(L, p));
    return 1;
}
static int k_statics(lua_State* L) {
    auto c = class_at(L, 1);
    auto o = of(L).api->class_default(c.c_str());
    if (!o.ptr) note_name(L, c);
    push_object(L, o);
    return 1;
}
static KeelObj class_named(lua_State* L, int i) {
    auto api = of(L).api;
    auto c = class_at(L, i);
    auto d = api->class_default(c.c_str());
    if (!d.ptr) note_name(L, c);
    return api->class_of(d);
}
static int k_class_of(lua_State* L) { // of an object, or the class with this name
    push_object(L, to_object(L, 1) ? of(L).api->class_of(check_object(L, 1)) : class_named(L, 1));
    return 1;
}
static int k_own(lua_State* L) {
    if (lua_isnoneornil(L, 1)) return lua_pushnil(L), 1;
    of(L).api->own(of(L).mod, check_object(L, 1));
    lua_settop(L, 1);
    return 1;
}
static int k_keep(lua_State* L) {
    if (lua_isnoneornil(L, 1)) return lua_pushnil(L), 1;
    keep(L, check_object(L, 1));
    lua_settop(L, 1);
    return 1;
}
static int k_world(lua_State* L) {
    auto w = of(L).api->world();
    push_object(L, of(L).api->alive(w) ? w : KeelObj{});
    return 1;
}
static int of_player(lua_State* L, const char* function) {
    InGame game(of(L));
    auto o = from_statics(of(L).api, function);
    game.done(L);
    push_object(L, o);
    return 1;
}
static int k_player(lua_State* L) { return of_player(L, "GetPlayerPawn"); }
static int k_controller(lua_State* L) { return of_player(L, "GetPlayerController"); }

static double part(lua_State* L, int table, const char* what, const char* name, double otherwise) {
    if (lua_getfield(L, table, name) == LUA_TNIL) return lua_pop(L, 1), otherwise;
    if (lua_type(L, -1) != LUA_TNUMBER) luaL_error(L, "spawn: %s.%s is not a number", what, name);
    auto v = lua_tonumber(L, -1);
    lua_pop(L, 1);
    return v;
}
static void set_xyz(lua_State* L, const char* field, double x, double y, double z) { // of the table on the stack
    lua_createtable(L, 0, 4);
    lua_pushnumber(L, x), lua_setfield(L, -2, "X");
    lua_pushnumber(L, y), lua_setfield(L, -2, "Y");
    lua_pushnumber(L, z), lua_setfield(L, -2, "Z");
    lua_setfield(L, -2, field);
}
static void push_transform(lua_State* L, int options) { // {location=, rotation=, scale=} as Unreal's Transform
    double x = 0, y = 0, z = 0, pitch = 0, yaw = 0, roll = 0, sx = 1, sy = 1, sz = 1;
    if (!lua_isnoneornil(L, options)) {
        luaL_checktype(L, options, LUA_TTABLE);
        for (lua_pushnil(L); lua_next(L, options); lua_pop(L, 1)) {
            std::string k = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : describe(L, -2);
            int v = lua_gettop(L);
            if (k == "scale" && lua_type(L, v) == LUA_TNUMBER)
                sx = sy = sz = lua_tonumber(L, v);
            else if (k != "location" && k != "rotation" && k != "scale")
                luaL_error(L, "spawn: '%s' is not one of location, rotation, scale", k.c_str());
            else if (!lua_istable(L, v))
                luaL_error(L, "spawn: %s is a table such as %s", k.c_str(),
                    k == "rotation" ? "{Pitch=0, Yaw=90, Roll=0}" : "{X=1, Y=2, Z=3}");
            else if (k == "location")
                x = part(L, v, "location", "X", 0), y = part(L, v, "location", "Y", 0),
                z = part(L, v, "location", "Z", 0);
            else if (k == "scale")
                sx = part(L, v, "scale", "X", 1), sy = part(L, v, "scale", "Y", 1), sz = part(L, v, "scale", "Z", 1);
            else
                pitch = part(L, v, "rotation", "Pitch", 0), yaw = part(L, v, "rotation", "Yaw", 0),
                roll = part(L, v, "rotation", "Roll", 0);
        }
    }
    lua_createtable(L, 0, 3);
    set_xyz(L, "Translation", x, y, z);
    set_xyz(L, "Scale3D", sx, sy, sz);
    // the engine's own way from angles to a quaternion
    const double half = 3.14159265358979323846 / 360;
    double sp = sin(pitch * half), cp = cos(pitch * half), sw = sin(yaw * half), cw = cos(yaw * half),
           sr = sin(roll * half), cr = cos(roll * half);
    set_xyz(L, "Rotation", cr * sp * sw - sr * cp * cw, -cr * sp * cw - sr * cp * sw, cr * cp * sw - sr * sp * cw);
    lua_getfield(L, -1, "Rotation");
    lua_pushnumber(L, cr * cp * cw + sr * sp * sw), lua_setfield(L, -2, "W");
    lua_pop(L, 1);
}
static void set_parameter(lua_State* L, Frame& f, const char* name, int value) {
    void* a = nullptr;
    auto p = f.f ? f.api->call_param_named(f.f, name, &a) : nullptr;
    if (!p) luaL_error(L, "spawn: this version of the game does it differently (%s is missing)", name);
    write_value(L, value, p, a, {name});
}
static int k_spawn(lua_State* L) {
    auto& s = of(L);
    auto api = s.api;
    lua_settop(L, 2);
    auto w = api->world();
    if (!api->alive(w)) return luaL_error(L, "spawn: there is no world yet; do it in keel.on_ready");
    KeelObj cls;
    if (to_object(L, 1))
        cls = check_object(L, 1);
    else if (std::string n = check_text(L, 1); n.starts_with('/'))
        cls = load_asset(L, n);
    else
        cls = class_named(L, 1);
    if (!cls.ptr)
        return luaL_error(L, "spawn: the class '%s' is not loaded; give its full path, /Game/...", lua_tostring(L, 1));
    push_object(L, cls);
    push_transform(L, 2);
    push_object(L, w);
    lua_pushliteral(L, "AlwaysSpawn");
    enum { Class = 3, Transform, World, Always };
    auto statics = api->class_default("GameplayStatics");
    Frame begin(api, statics, "BeginDeferredActorSpawnFromClass"), end(api, statics, "FinishSpawningActor");
    set_parameter(L, begin, "WorldContextObject", World);
    set_parameter(L, begin, "ActorClass", Class);
    set_parameter(L, begin, "SpawnTransform", Transform);
    set_parameter(L, begin, "CollisionHandlingOverride", Always);
    void* a;
    InGame first(s);
    api->call_invoke(begin.f);
    first.done(L);
    auto actor = api->call_param(begin.f, -1, &a) ? api->wrap(*(void**)a) : KeelObj{};
    if (!actor.ptr)
        return luaL_error(L, "spawn: the game did not create a %s", string_of(api, api->obj_name, cls).c_str());
    push_object(L, actor);
    set_parameter(L, end, "Actor", lua_gettop(L));
    set_parameter(L, end, "SpawnTransform", Transform);
    InGame second(s);
    api->call_invoke(end.f);
    second.done(L);
    return 1;
}

static int k_valid(lua_State* L) {
    auto o = to_object(L, 1);
    lua_pushboolean(L, o && of(L).api->alive(*o));
    return 1;
}
static int k_name(lua_State* L) { return push(L, string_of(of(L).api, of(L).api->obj_name, check_object(L, 1))), 1; }
static int k_path(lua_State* L) { return push(L, string_of(of(L).api, of(L).api->obj_path, check_object(L, 1))), 1; }
static int k_class_name(lua_State* L) {
    auto api = of(L).api;
    return push(L, string_of(api, api->obj_name, api->class_of(check_object(L, 1)))), 1;
}
static int k_is_a(lua_State* L) { // false for nothing and for what is gone, so that it can be asked about anything
    auto c = class_at(L, 2);
    auto o = to_object(L, 1);
    if (!o && !lua_isnoneornil(L, 1)) luaL_typeerror(L, 1, "object");
    lua_pushboolean(L, o && of(L).api->is_a(*o, c.c_str()));
    return 1;
}

// ---------------------------------------------------------------- settings and memory
static int k_config(lua_State* L) {
    auto& s = of(L);
    std::string key = check_text(L, 1);
    char probe[2];
    lua_settop(L, 2);
    if (s.api->config(s.mod, key.c_str(), probe, sizeof probe) < 0) return 1; // the default, or nil
    auto v = text([&](char* b, int n) { return s.api->config(s.mod, key.c_str(), b, n); });
    auto low = v;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return (char)tolower(c); });
    auto wanted = lua_type(L, 2); // the default says what kind of value it is; without one, the value itself does
    bool yes = low == "true", no = low == "false";
    if (wanted == LUA_TBOOLEAN)
        yes |= low == "1" || low == "yes" || low == "on", no |= low == "0" || low == "no" || low == "off";
    if ((yes || no) && (wanted == LUA_TBOOLEAN || wanted == LUA_TNIL)) return lua_pushboolean(L, yes), 1;
    if ((wanted == LUA_TNUMBER || wanted == LUA_TNIL) && lua_stringtonumber(L, v.c_str())) return 1;
    if (wanted != LUA_TNUMBER && wanted != LUA_TBOOLEAN) return push(L, v), 1;
    if (v.empty()) return 1;
    if (s.told.size() < 100 && s.told.insert(key + "=" + v).second) // once
        s.api->log(s.mod, KEEL_LOG_WARN,
            ("setting " + key + " = " + v + " is not " + (wanted == LUA_TNUMBER ? "a number" : "true or false") +
                ", so the default is used")
                .c_str());
    return 1;
}
static std::string value_text(lua_State* L, int i) {
    if (lua_type(L, i) == LUA_TBOOLEAN) return lua_toboolean(L, i) ? "true" : "false";
    if (lua_type(L, i) != LUA_TSTRING && lua_type(L, i) != LUA_TNUMBER) luaL_typeerror(L, i, "text, number or boolean");
    if (lua_type(L, i) == LUA_TNUMBER && !lua_isinteger(L, i)) { // %.14g of Lua loses some
        char b[64];
        snprintf(b, sizeof b, "%.17g", lua_tonumber(L, i));
        if (char c[64]; snprintf(c, sizeof c, "%.14g", lua_tonumber(L, i)) && strtod(c, nullptr) == lua_tonumber(L, i))
            return c;
        return b;
    }
    lua_pushvalue(L, i); // what follows would turn a number into a text in place
    std::string s = check_text(L, lua_gettop(L));
    lua_pop(L, 1);
    return s;
}
static int k_set_config(lua_State* L) {
    auto& s = of(L);
    std::string key = check_text(L, 1), v = value_text(L, 2);
    if (v.size() > 10000) return luaL_argerror(L, 2, "too long for a setting");
    InGame game(s); // the mod's own on_config functions run in here
    bool ok = s.api->config_set(s.mod, key.c_str(), v.c_str());
    game.done(L);
    return ok ? 0 : luaL_error(L, "the setting '%s' could not be changed; the log says why", key.c_str());
}
static int k_remember(lua_State* L) {
    auto& s = of(L);
    std::string key = check_text(L, 1), v;
    if (!lua_isnoneornil(L, 2)) // the first letter keeps the type
        v = (lua_type(L, 2) == LUA_TBOOLEAN ? "b" : lua_type(L, 2) == LUA_TNUMBER ? "n" : "s") + value_text(L, 2);
    size_t all = key.size() + v.size();
    for (auto& [k, n] : s.remembered) all += k == key ? 0 : k.size() + n;
    if (all > (1u << 20) || (s.remembered.size() >= 1000 && !s.remembered.contains(key)))
        return luaL_error(L, "remember is for a few small values, 1000 of them or 1 MB at most");
    s.remembered[key] = v.size();
    s.api->state_set(s.mod, key.c_str(), v.c_str());
    return 0;
}
static int k_recall(lua_State* L) {
    auto& s = of(L);
    std::string key = check_text(L, 1);
    auto v = text([&](char* b, int n) { return s.api->state_get(s.mod, key.c_str(), b, n); });
    if (v.empty())
        lua_pushnil(L);
    else if (v[0] == 'b')
        lua_pushboolean(L, v == "btrue");
    else if (v[0] != 'n' || !lua_stringtonumber(L, v.c_str() + 1))
        push(L, v.substr(1));
    return 1;
}
static int k_mod_running(lua_State* L) {
    char b[2];
    lua_pushboolean(L, of(L).api->mod_version(check_text(L, 1), b, sizeof b) >= 0);
    return 1;
}
static int k_notify(lua_State* L) {
    std::string s = luaL_tolstring(L, 1, nullptr);
    lua_pop(L, 1);
    of(L).api->notify(of(L).mod, s.c_str(), lua_isnoneornil(L, 2) ? 4 : seconds_at(L, 2));
    return 0;
}

void open_keel(lua_State* L) {
    const luaL_Reg all[] = {{"log", log_info}, {"warn", log_warn}, {"notify", k_notify}, {"hook", k_hook},
        {"hook_after", k_hook_after}, {"on_tick", k_on_tick}, {"on_ready", k_on_ready}, {"on_world", k_on_world},
        {"on_config", k_on_config}, {"on_key", k_on_key}, {"on_unload", k_on_unload}, {"after", k_after},
        {"every", k_every}, {"next_frame", k_next_frame}, {"remove", k_remove},
        {"before_save", k_on_save<KEEL_SAVE_BEGIN>}, {"after_save", k_on_save<KEEL_SAVE_END>}, {"command", k_command},
        {"find", k_find}, {"find_first", k_find_first}, {"find_all", k_find_all}, {"load", k_load},
        {"statics", k_statics}, {"class_of", k_class_of}, {"spawn", k_spawn}, {"own", k_own}, {"keep", k_keep},
        {"world", k_world}, {"player", k_player}, {"controller", k_controller}, {"config", k_config},
        {"set_config", k_set_config}, {"remember", k_remember}, {"recall", k_recall}, {"mod_running", k_mod_running},
        {"valid", k_valid}, {"name", k_name}, {"path", k_path}, {"class_name", k_class_name}, {"is_a", k_is_a},
        {nullptr, nullptr}};
    luaL_newlib(L, all);
    add_files(L);
    lua_pushstring(L, of(L).api->keel_version());
    lua_setfield(L, -2, "version");
}
} // namespace script
