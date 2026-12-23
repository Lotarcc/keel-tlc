// Lua's string library, unmodified, but with a clock. Its pattern matching can take years for a short text, and the time
// limit of the interpreter does not see that because no Lua code runs meanwhile. The library tests for rare mistakes with
// l_unlikely at every step of a match, so that macro is where the time is looked at.
#define LUA_LIB
#include "script_internal.h"
#include <cstring>

static bool late();
static int compare(const void* a, const void* b, size_t n) { return late() ? 0 : memcmp(a, b, n); }

#include <ctype.h>
#include <float.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef l_unlikely
#define l_unlikely(x) ((x) || late())
#define memcmp compare
#define luaopen_string keel_string_library
#include "lstrlib.c"
#undef memcmp

static bool late() { return script::running && script::running->over(); }

static void check_pattern(lua_State* L) { // a class in [] is searched without any l_unlikely
    size_t n = 0;
    const char* p = luaL_checklstring(L, 2, &n);
    if (n > 256 && memchr(p, '[', n)) luaL_argerror(L, 2, "a pattern with [ ] may have up to 256 characters");
}
template <lua_CFunction F> static int checked(lua_State* L) {
    check_pattern(L);
    int n = F(L);
    script::check_stop(L);
    return n;
}
static int rep(lua_State* L) { // nothing, repeated for ever
    size_t a = 0, b = 0;
    luaL_checklstring(L, 1, &a);
    luaL_optlstring(L, 3, "", &b);
    if (!a && !b) return lua_pushliteral(L, ""), 1;
    return str_rep(L);
}
int script::open_string(lua_State* L) {
    keel_string_library(L);
    const luaL_Reg own[] = {{"find", checked<str_find>}, {"match", checked<str_match>}, {"gmatch", checked<gmatch>},
        {"gsub", checked<str_gsub>}, {"rep", rep}, {nullptr, nullptr}};
    luaL_setfuncs(L, own, 0);
    lua_pushnil(L);
    lua_setfield(L, -2, "dump"); // bytecode is not checked by Lua and could be used to break out
    lua_pushliteral(L, "");
    lua_getmetatable(L, -1);
    lua_pushboolean(L, 0);
    lua_setfield(L, -2, "__metatable");
    lua_settop(L, 1);
    return 1;
}
