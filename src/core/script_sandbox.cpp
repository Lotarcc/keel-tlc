// What a script may use of plain Lua. The rule for everything here: no files outside the mod's folder, no programs, no
// bytecode, and no way to outlive the time limit. Functions that catch errors are Lua's own with one difference: they do
// not catch the error that ends a script which ran too long.
#include "lua_ue4ss.h"
#include "script_internal.h"
#include <algorithm>
#include <cctype>

namespace script {
// ---------------------------------------------------------------- pcall and friends (after lbaselib.c)
static int caught(lua_State* L, int status, lua_KContext extra) {
    check_stop(L);
    if (status != LUA_OK && status != LUA_YIELD) {
        lua_pushboolean(L, 0);
        lua_pushvalue(L, -2);
        return 2;
    }
    return lua_gettop(L) - (int)extra;
}
static int pcall(lua_State* L) {
    luaL_checkany(L, 1);
    lua_pushboolean(L, 1);
    lua_insert(L, 1);
    return caught(L, lua_pcallk(L, lua_gettop(L) - 2, LUA_MULTRET, 0, 0, caught), 0);
}
// Lua calls a message handler with the hook switched off when the error came from the hook, so then it is left out.
static int handler(lua_State* L) {
    if (of(L).stop != Stop::No) return 1;
    lua_settop(L, 1);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, 1, 1);
    return 1;
}
static int xpcall(lua_State* L) {
    int n = lua_gettop(L);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_pushvalue(L, 2);
    lua_pushcclosure(L, handler, 1);
    lua_replace(L, 2);
    lua_pushboolean(L, 1);
    lua_pushvalue(L, 1);
    lua_rotate(L, 3, 2);
    return caught(L, lua_pcallk(L, n - 2, LUA_MULTRET, 2, 2, caught), 2);
}

// ---------------------------------------------------------------- coroutines (after lcorolib.c)
// A coroutine that was ended by the time limit keeps its hook switched off for good. No code may run in it again, not even
// its __close functions. It is marked in the free bit of the pointer every thread carries.
static uintptr_t& mark(lua_State* co) { return *(uintptr_t*)lua_getextraspace(co); }
static lua_State* to_thread(lua_State* L) {
    auto co = lua_tothread(L, 1);
    luaL_argexpected(L, co, 1, "thread");
    return co;
}
static int resume(lua_State* L, lua_State* co, int args) { // number of results, or -1 and a message
    if (!lua_checkstack(co, args)) return lua_pushliteral(L, "too many arguments to resume"), -1;
    lua_xmove(L, co, args);
    int n = 0;
    int status = lua_resume(co, L, args, &n);
    if (status == LUA_OK || status == LUA_YIELD) {
        check_stop(L);
        if (!lua_checkstack(L, n + 1)) return lua_pop(co, n), lua_pushliteral(L, "too many results to resume"), -1;
        lua_xmove(co, L, n);
        return n;
    }
    if (of(L).stop != Stop::No) {
        mark(co) |= 1;
        raise_stop(L);
    }
    lua_xmove(co, L, 1);
    return -1;
}
static int co_resume(lua_State* L) {
    auto co = to_thread(L);
    int n = resume(L, co, lua_gettop(L) - 1);
    lua_pushboolean(L, n >= 0);
    lua_insert(L, n < 0 ? -2 : -(n + 1));
    return n < 0 ? 2 : n + 1;
}
static int wrapped(lua_State* L) {
    auto co = lua_tothread(L, lua_upvalueindex(1));
    int n = resume(L, co, lua_gettop(L));
    if (n >= 0) return n;
    int status = lua_status(co);
    if (status != LUA_OK && status != LUA_YIELD && !(mark(co) & 1)) {
        status = lua_closethread(co, L);
        check_stop(L);
        lua_xmove(co, L, 1);
    }
    if (status != LUA_ERRMEM && lua_type(L, -1) == LUA_TSTRING) {
        luaL_where(L, 1);
        lua_insert(L, -2);
        lua_concat(L, 2);
    }
    return lua_error(L);
}
static int co_create(lua_State* L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    auto co = lua_newthread(L);
    lua_pushvalue(L, 1);
    lua_xmove(L, co, 1);
    return 1;
}
static int co_wrap(lua_State* L) {
    co_create(L);
    lua_pushcclosure(L, wrapped, 1);
    return 1;
}
static int co_close(lua_State* L) {
    auto co = to_thread(L);
    lua_Debug d;
    int status = lua_status(co);
    if (co == L || (status == LUA_OK && lua_getstack(co, 0, &d)))
        return luaL_error(L, "cannot close a running coroutine");
    if (mark(co) & 1) return lua_pushboolean(L, 0), lua_pushliteral(L, "it was stopped because it ran too long"), 2;
    status = lua_closethread(co, L);
    if (of(L).over()) {
        mark(co) |= 1;
        raise_stop(L);
    }
    lua_pushboolean(L, status == LUA_OK);
    if (status == LUA_OK) return 1;
    lua_xmove(co, L, 1);
    return 2;
}

// ---------------------------------------------------------------- the rest of the base library
static int set_metatable(lua_State* L) {
    if (lua_istable(L, 2)) {
        lua_pushliteral(L, "__gc");
        // Lua runs these with the time limit switched off
        if (lua_rawget(L, 2) != LUA_TNIL)
            return luaL_error(L, "__gc is not available to Keel mods; use keel.on_unload");
        lua_pop(L, 1);
    }
    return lua_tocfunction(L, lua_upvalueindex(1))(L);
}
static int load_text(lua_State* L) { // load, but never bytecode
    if (lua_gettop(L) < 3) lua_settop(L, 3);
    lua_pushliteral(L, "t");
    lua_replace(L, 3);
    int n = lua_tocfunction(L, lua_upvalueindex(1))(L);
    check_stop(L); // a reader function that never ends
    return n;
}
static int collect(lua_State* L) {
    static const char* const names[] = {"collect", "count", "step", "isrunning", "stop", "restart", "incremental",
        "generational", "setpause", "setstepmul", nullptr};
    int what = luaL_checkoption(L, 1, "collect", names);
    if (what == 1)
        lua_pushnumber(L, of(L).used / 1024.0);
    else if (what == 3)
        lua_pushboolean(L, 1);
    else
        lua_pushinteger(L, 0); // Lua does it by itself; doing it at once would only hold up the game
    return 1;
}
static int say(lua_State* L, int level) {
    std::string s;
    for (int i = 1, n = lua_gettop(L); i <= n; ++i) {
        size_t k;
        const char* t = luaL_tolstring(L, i, &k);
        if (i > 1) s += ' ';
        s.append(t, k);
        lua_pop(L, 1);
        if (s.size() > 8000) {
            s.resize(8000);
            s += "...";
            break;
        }
    }
    while (!s.empty() && s.back() == '\n') s.pop_back();
    std::replace(s.begin(), s.end(), '\0', ' ');
    auto& me = of(L);
    me.api->log(me.mod, level, s.c_str());
    return 0;
}
int log_info(lua_State* L) { return say(L, KEEL_LOG_INFO); }
int log_warn(lua_State* L) { return say(L, KEEL_LOG_WARN); }

// ---------------------------------------------------------------- files of the mod
static std::wstring wide(std::string_view s) {
    std::wstring w(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), w.data(), (int)w.size());
    return w;
}
struct Handle {
    HANDLE h;
    ~Handle() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
};
static std::wstring real_path(HANDLE h) {
    std::wstring s(1024, 0);
    DWORD n = GetFinalPathNameByHandleW(h, s.data(), (DWORD)s.size(), 0);
    if (n >= s.size()) {
        s.resize(n + 1);
        n = GetFinalPathNameByHandleW(h, s.data(), (DWORD)s.size(), 0);
    }
    s.resize(n < s.size() ? n : 0);
    return s;
}
static bool plain_name(std::string_view part) {                                 // one step of a path
    if (part.empty() || part.back() == '.' || part.back() == ' ') return false; // also . and ..
    return std::none_of(part.begin(), part.end(), [](unsigned char c) { return c < 32 || strchr(":*?\"<>|", c); });
}
bool read_file(const State& s, std::string name, std::string& out, std::string& why) {
    std::replace(name.begin(), name.end(), '\\', '/');
    for (size_t at = 0; at <= name.size();) {
        auto end = (std::min)(name.find('/', at), name.size());
        if (!plain_name(std::string_view(name).substr(at, end - at)))
            return why = "is not a file inside the mod's folder; write it like data/list.txt", false;
        at = end + 1;
    }
    std::replace(name.begin(), name.end(), '/', '\\');
    auto w = wide(name);
    if (w.empty()) return why = "is not a usable file name", false;
    enum { Share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE };
    Handle f{CreateFileW((s.dir + L"\\" + w).c_str(), GENERIC_READ, Share, nullptr, OPEN_EXISTING, 0, nullptr)};
    if (f.h == INVALID_HANDLE_VALUE) {
        auto e = GetLastError();
        why = e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? "is not there"
              : e == ERROR_SHARING_VIOLATION                         ? "is in use by another program"
                                                                     : "cannot be opened";
        return false;
    }
    if (GetFileType(f.h) != FILE_TYPE_DISK) return why = "is not a file", false; // CON and the like
    // a link inside the folder must not lead out of it
    Handle d{CreateFileW(s.dir.c_str(), 0, Share, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr)};
    auto home = real_path(d.h) + L"\\", file = real_path(f.h);
    if (home.size() < 4 || file.size() <= home.size() || _wcsnicmp(home.c_str(), file.c_str(), home.size()) != 0)
        return why = "is a link that leads out of the mod's folder", false;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(f.h, &size) || size.QuadPart > (LONGLONG)MaxText) return why = "is bigger than 16 MB", false;
    out.resize((size_t)size.QuadPart);
    DWORD got = 0;
    if (!ReadFile(f.h, out.data(), (DWORD)out.size(), &got, nullptr)) return why = "cannot be read", false;
    out.resize(got);
    if (out.starts_with("\xEF\xBB\xBF")) out.erase(0, 3); // some editors begin a file with this mark
    return true;
}
void compile(lua_State* L, const std::string& text, const std::string& name) {
    if (luaL_loadbufferx(L, text.data(), text.size(), ("@" + name).c_str(), "t") != LUA_OK) lua_error(L);
}
static int read_text(lua_State* L) {
    std::string out, why, name = check_text(L, 1);
    if (!read_file(of(L), name, out, why)) {
        lua_pushnil(L);
        lua_pushfstring(L, "%s %s", name.c_str(), why.c_str());
        return 2;
    }
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}
// require "parts.menu" runs parts\menu.lua of this mod, once. The results are kept in upvalue 1.
static int require(lua_State* L) {
    std::string name = check_text(L, 1);
    lua_settop(L, 1);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_pushvalue(L, 1);
    if (lua_rawget(L, 2) != LUA_TNIL) {
        if (lua_islightuserdata(L, -1))
            return luaL_error(L, "'%s' is required while it is still loading: two files need each other", name.c_str());
        return 1;
    }
    lua_pop(L, 1);
    std::string file = name, text, why;
    bool good = std::all_of(name.begin(), name.end(), [](unsigned char c) { return isalnum(c) || strchr("_-./", c); });
    std::replace(file.begin(), file.end(), '.', '/');
    file += ".lua";
    if (name == "keel.ue4ss")
        text = ue4ss_module;
    else if (!good || !read_file(of(L), file, text, why)) {
        if (!good) why = "is not a name for a file of this mod; use letters, digits, - and _";
        return luaL_error(L, "require: %s %s", good ? file.c_str() : ("'" + name + "'").c_str(), why.c_str());
    }
    lua_pushvalue(L, 1);
    lua_pushlightuserdata(L, L);
    lua_rawset(L, 2);
    compile(L, text, name == "keel.ue4ss" ? "keel.ue4ss" : file);
    lua_pushvalue(L, 1);
    int failed = lua_pcall(L, 1, 1, 0);
    if (failed || lua_isnil(L, -1)) { // nothing returned counts as true; a failed one may be tried again
        lua_pushvalue(L, 1);
        failed ? lua_pushnil(L) : lua_pushboolean(L, 1);
        lua_rawset(L, 2);
        if (failed) return lua_error(L);
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushvalue(L, 1);
    lua_pushvalue(L, -2);
    lua_rawset(L, 2);
    return 1;
}

// ---------------------------------------------------------------- putting it together
static void keep_only(lua_State* L, std::initializer_list<const char*> names) { // of the table on the stack
    lua_newtable(L);
    for (auto n : names) {
        lua_getfield(L, -2, n);
        lua_setfield(L, -2, n);
    }
    lua_remove(L, -2);
}
static void replace(lua_State* L, const char* name, lua_CFunction f) { // f gets the original as its upvalue
    lua_getfield(L, -1, name);
    lua_pushcclosure(L, f, 1);
    lua_setfield(L, -2, name);
}
void open_sandbox(lua_State* L) {
    luaL_requiref(L, "_G", luaopen_base, 1);
    keep_only(L, {"assert", "error", "getmetatable", "ipairs", "load", "next", "pairs", "rawequal", "rawget", "rawlen",
                     "rawset", "select", "setmetatable", "tonumber", "tostring", "type", "_VERSION"});
    replace(L, "load", load_text);
    replace(L, "setmetatable", set_metatable);
    const luaL_Reg own[] = {
        {"pcall", pcall}, {"xpcall", xpcall}, {"collectgarbage", collect}, {"print", log_info}, {nullptr, nullptr}};
    luaL_setfuncs(L, own, 0);
    lua_newtable(L);
    lua_pushcclosure(L, require, 1);
    lua_setfield(L, -2, "require");
    lua_pushvalue(L, -1);
    lua_setfield(L, -2, "_G");

    auto library = [&](const char* name, lua_CFunction open) {
        lua_pushcfunction(L, open);
        lua_call(L, 0, 1);
        return name;
    };
    lua_setfield(L, -2, library("string", open_string));
    lua_setfield(L, -2, library("table", open_table));
    lua_setfield(L, -2, library("math", luaopen_math));
    lua_setfield(L, -2, library("utf8", luaopen_utf8));
    auto os = library("os", luaopen_os);
    keep_only(L, {"clock", "date", "difftime", "time"});
    lua_setfield(L, -2, os);
    auto debug = library("debug", luaopen_debug);
    keep_only(L, {"traceback"});
    lua_setfield(L, -2, debug);
    auto co = library("coroutine", luaopen_coroutine);
    keep_only(L, {"isyieldable", "running", "status", "yield"});
    const luaL_Reg threads[] = {
        {"close", co_close}, {"create", co_create}, {"resume", co_resume}, {"wrap", co_wrap}, {nullptr, nullptr}};
    luaL_setfuncs(L, threads, 0);
    lua_setfield(L, -2, co);

    lua_rawseti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS); // the new table is the one scripts see
    lua_pushnil(L);
    lua_setfield(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);
}
void add_files(lua_State* L) { // to the table keel
    lua_pushcfunction(L, read_text);
    lua_setfield(L, -2, "read_text");
}
} // namespace script
