// Lua's table library, unmodified, but with a clock: table.move({}, 1, 2^60, 2) would keep the game waiting for ever. All
// its loops fetch values with lua_geti, so that is where the time is looked at.
#define LUA_LIB
#include "script_internal.h"

static int fetch(lua_State* L, int index, lua_Integer n) {
    script::check_stop(L);
    return lua_geti(L, index, n);
}
#define luaopen_table keel_table_library
#define lua_geti fetch
#include "ltablib.c"
int script::open_table(lua_State* L) { return keel_table_library(L); }
