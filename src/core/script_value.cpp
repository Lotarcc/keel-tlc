// The game's objects and values in Lua, both ways. While an address inside the game is in use, no Lua code may run (it could
// destroy the object), so tables are only read raw, without their metamethods.
#include "script_internal.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace script {
static const char Object[] = "object", HookCall[] = "hook call";
static char cache_key, methods_key;

// ---------------------------------------------------------------- texts for messages
std::string object_text(const KeelApi* api, KeelObj o) {
    if (!api->alive(o)) return "an object that no longer exists";
    auto cls = api->class_of(o);
    return text([&](char* b, int n) { return api->obj_name(o, b, n); }) + " (" +
           text([&](char* b, int n) { return api->obj_name(cls, b, n); }) + ")";
}
std::string describe(lua_State* L, int i) {
    if (auto o = to_object(L, i)) return object_text(of(L).api, *o);
    switch (lua_type(L, i)) {
    case LUA_TNONE:
    case LUA_TNIL: return "nil";
    case LUA_TBOOLEAN: return lua_toboolean(L, i) ? "true" : "false";
    case LUA_TNUMBER: {
        char b[64];
        if (lua_isinteger(L, i))
            snprintf(b, sizeof b, "%lld", lua_tointeger(L, i));
        else
            snprintf(b, sizeof b, "%.14g", lua_tonumber(L, i));
        return std::string("the number ") + b;
    }
    case LUA_TSTRING: {
        size_t n;
        const char* s = lua_tolstring(L, i, &n);
        return "the text \"" + std::string(s, (std::min)(n, (size_t)60)) + (n > 60 ? "...\"" : "\"");
    }
    default: return std::string("a ") + luaL_typename(L, i);
    }
}
static int distance(std::string_view a, std::string_view b) { // how many letters differ, whatever their case
    std::vector<int> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = (int)j;
    for (size_t i = 1; i <= a.size(); ++i) {
        int diagonal = row[0];
        row[0] = (int)i;
        for (size_t j = 1; j <= b.size(); ++j) {
            int cost = tolower((unsigned char)a[i - 1]) != tolower((unsigned char)b[j - 1]);
            diagonal = std::exchange(row[j], (std::min)({row[j] + 1, row[j - 1] + 1, diagonal + cost}));
        }
    }
    return row[b.size()];
}
std::string suggest(const std::vector<std::string>& names, std::string_view wrong) {
    if (wrong.size() > 60) return {};
    std::vector<std::pair<int, std::string_view>> close;
    for (auto& n : names) {
        if (n.size() > 200 || n.empty()) continue;
        bool part = wrong.size() > 2 && n.size() > wrong.size() && !_strnicmp(n.c_str(), wrong.data(), wrong.size());
        int d = part ? 1 : distance(n, wrong);
        if (d <= (std::max)(1, (int)wrong.size() / 3) && d < (int)wrong.size()) close.push_back({d, n});
    }
    std::sort(close.begin(), close.end());
    close.erase(std::unique(close.begin(), close.end()), close.end());
    if (close.size() > 3) close.resize(3);
    std::string r;
    for (size_t i = 0; i < close.size(); ++i)
        r += (!i ? " Did you mean '" : i + 1 == close.size() ? "' or '" : "', '") + std::string(close[i].second);
    return r.empty() ? r : r + "'?";
}
const char* check_text(lua_State* L, int i) {
    size_t n;
    const char* s = luaL_checklstring(L, i, &n);
    if (strlen(s) != n) luaL_argerror(L, i, "the text has a zero byte in it");
    return s;
}
void note_name(lua_State* L, const std::string& n) {
    auto& seen = of(L).new_names;
    if (seen.contains(n)) return;
    if (seen.size() >= limits.names)
        luaL_error(
            L, "this mod asked for %d names the game does not know; are they made up in a loop?", (int)limits.names);
    seen.insert(n);
}
[[noreturn]] static void raise(lua_State* L, const std::string& s) {
    luaL_error(L, "%s", s.c_str());
    throw 0; // not reached
}

// ---------------------------------------------------------------- objects
const KeelObj* to_object(lua_State* L, int i) { return (const KeelObj*)luaL_testudata(L, i, Object); }
KeelObj check_object(lua_State* L, int i) {
    auto o = to_object(L, i);
    if (!o) luaL_typeerror(L, i, Object);
    if (!of(L).api->alive(*o)) luaL_argerror(L, i, "this object no longer exists; check it with keel.valid");
    return *o;
}
static bool same(const KeelObj& a, const KeelObj& b) {
    return a.ptr == b.ptr && a.index == b.index && a.name == b.name && a.name_num == b.name_num;
}
void push_object(lua_State* L, KeelObj o) {
    if (!o.ptr) return lua_pushnil(L);
    o.reserved = 0;
    luaL_checkstack(L, 6, nullptr);
    // the same object is the same value as long as a script holds it, so that it works as a key of a table
    lua_rawgetp(L, LUA_REGISTRYINDEX, &cache_key);
    lua_pushlstring(L, (const char*)&o, sizeof o);
    lua_pushvalue(L, -1);
    if (lua_rawget(L, -3) == LUA_TNIL) {
        lua_pop(L, 1);
        *(KeelObj*)lua_newuserdatauv(L, sizeof o, 0) = o;
        luaL_setmetatable(L, Object);
        lua_pushvalue(L, -2);
        lua_pushvalue(L, -2);
        lua_rawset(L, -5);
    }
    lua_replace(L, -3);
    lua_pop(L, 1);
}

// ---------------------------------------------------------------- reading
enum class Kind {
    Bool,
    Float,
    Double,
    Int,
    UInt,
    Enum,
    Str,
    Name,
    Text,
    Object,
    Weak,
    Soft,
    Interface,
    Struct,
    Array,
    Event,
    Other
};
static Kind kind(std::string_view t) {
    static const std::unordered_map<std::string_view, Kind> all = {{"BoolProperty", Kind::Bool},
        {"FloatProperty", Kind::Float}, {"DoubleProperty", Kind::Double}, {"IntProperty", Kind::Int},
        {"Int64Property", Kind::Int}, {"Int16Property", Kind::Int}, {"Int8Property", Kind::Int},
        {"UInt16Property", Kind::UInt}, {"UInt32Property", Kind::UInt}, {"UInt64Property", Kind::UInt},
        {"ByteProperty", Kind::Enum}, {"EnumProperty", Kind::Enum}, {"StrProperty", Kind::Str},
        {"NameProperty", Kind::Name}, {"TextProperty", Kind::Text}, {"ObjectProperty", Kind::Object},
        {"ClassProperty", Kind::Object}, {"WeakObjectProperty", Kind::Weak}, {"SoftObjectProperty", Kind::Soft},
        {"SoftClassProperty", Kind::Soft}, {"InterfaceProperty", Kind::Interface}, {"StructProperty", Kind::Struct},
        {"ArrayProperty", Kind::Array}};
    auto i = all.find(t);
    return i != all.end() ? i->second : t.find("Delegate") != t.npos ? Kind::Event : Kind::Other;
}
static std::string prop_text(const KeelApi* api, KeelProp* p, const void* a) {
    return text([&](char* b, int n) { return api->text_get(p, a, b, n); });
}
static std::string prop_name(const KeelApi* api, KeelProp* p) {
    return text([&](char* b, int n) { return api->prop_name(p, b, n); });
}
static std::string type_text(const KeelApi* api, KeelProp* p) {
    return text([&](char* b, int n) { return api->type_text(p, b, n); });
}
static bool is_number(std::string_view s) {
    if (s.starts_with('-')) s.remove_prefix(1);
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}
// Text for the player comes with its translation key: NSLOCTEXT("menu", "ok", "OK"). Scripts want the last part.
static std::string plain_text(const std::string& s) {
    if (!s.ends_with(')') || !(s.starts_with("NSLOCTEXT(") || s.starts_with("INVTEXT(") || s.starts_with("LOCTEXT(")))
        return s;
    std::string part;
    for (size_t i = s.find('"'); i < s.size(); i = s.find('"', i + 1)) {
        part.clear();
        for (++i; i < s.size() && s[i] != '"'; ++i) {
            if (s[i] == '\\' && i + 1 < s.size()) {
                char c = s[++i];
                part += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
            } else
                part += s[i];
        }
    }
    return part;
}
static KeelObj by_path(const KeelApi* api, const std::string& s) { // BP_X_C'/Game/Map.Map:Level.X' or just the path
    auto a = s.find('\''), b = s.rfind('\'');
    auto p = a != s.npos && b > a ? s.substr(a + 1, b - a - 1) : s;
    return p.empty() || p == "None" ? KeelObj{} : api->find(p.c_str());
}
static void read(lua_State* L, KeelProp* p, void* a, const KeelPropInfo& i, int depth);
static void read_any(lua_State* L, KeelProp* p, void* a, int depth) { // also the rare int Values[4]
    KeelPropInfo i{};
    of(L).api->prop_info(p, &i);
    if (i.array_dim <= 1) return read(L, p, a, i, depth);
    luaL_checkstack(L, 4, nullptr);
    lua_createtable(L, i.array_dim, 0);
    for (int k = 0; k < i.array_dim; ++k) {
        read(L, p, (char*)a + (size_t)k * i.size, i, depth);
        lua_rawseti(L, -2, k + 1);
    }
}
static void read(lua_State* L, KeelProp* p, void* a, const KeelPropInfo& i, int depth) {
    auto api = of(L).api;
    auto push = [&](const std::string& s) { lua_pushlstring(L, s.data(), s.size()); };
    if (depth > 12) return lua_pushnil(L); // a tree that contains itself
    luaL_checkstack(L, 8, nullptr);
    switch (kind(i.type)) {
    case Kind::Bool: return lua_pushboolean(L, (*(uint8_t*)a & i.bool_mask) != 0);
    case Kind::Float: return lua_pushnumber(L, *(float*)a);
    case Kind::Double: return lua_pushnumber(L, *(double*)a);
    case Kind::Int:
        return lua_pushinteger(L, i.size == 1   ? *(int8_t*)a
                                  : i.size == 2 ? *(int16_t*)a
                                  : i.size == 4 ? *(int32_t*)a
                                                : *(int64_t*)a);
    case Kind::UInt:
        return lua_pushinteger(L, i.size == 2   ? *(uint16_t*)a
                                  : i.size == 4 ? *(uint32_t*)a
                                                : (lua_Integer) * (uint64_t*)a);
    case Kind::Enum: { // a byte without names is a number
        auto s = prop_text(api, p, a);
        return is_number(s) ? lua_pushinteger(L, strtoll(s.c_str(), nullptr, 10)) : push(s);
    }
    case Kind::Text: return push(plain_text(prop_text(api, p, a)));
    case Kind::Object:
    case Kind::Interface: return push_object(L, api->wrap(*(void**)a));
    case Kind::Weak: return push_object(L, by_path(api, prop_text(api, p, a)));
    case Kind::Soft: {
        auto s = prop_text(api, p, a);
        return s.empty() || s == "None" ? lua_pushnil(L) : push(s);
    }
    case Kind::Struct: {
        lua_newtable(L);
        for (int k = 0;; ++k) {
            char small[256];
            int n = api->member_name(p, k, small, sizeof small);
            if (n < 0) return;
            auto name = n < (int)sizeof small ? std::string(small, n)
                                              : text([&](char* b, int c) { return api->member_name(p, k, b, c); });
            void* at;
            auto f = api->field(p, a, name.c_str(), &at);
            if (!f) continue;
            read_any(L, f, at, depth + 1);
            lua_setfield(L, -2, name.c_str());
        }
    }
    case Kind::Array: {
        void* data;
        int n;
        KeelProp* inner;
        KeelPropInfo e{};
        if (!api->array(p, a, &data, &n, &inner) || !api->prop_info(inner, &e)) return lua_pushnil(L);
        lua_createtable(L, n, 0);
        for (int k = 0; k < n; ++k) {
            if (k % 256 == 255) check_stop(L);
            read(L, inner, (char*)data + (size_t)k * e.size, e, depth + 1);
            lua_rawseti(L, -2, k + 1);
        }
        return;
    }
    case Kind::Event: return lua_pushnil(L);
    default: return push(prop_text(api, p, a)); // names and texts; maps, sets and rare types as the engine writes them
    }
}
void read_value(lua_State* L, KeelProp* p, void* a) { read_any(L, p, a, 0); }

// ---------------------------------------------------------------- writing
static std::string place(const At& at) {
    std::string s = at.index ? "[" + std::to_string(at.index) + "]" : at.name;
    if (!at.in) return s;
    return place(*at.in) + (at.index ? s : "." + s);
}
[[noreturn]] static void wrong(lua_State* L, int i, const At& at, const std::string& wants) {
    raise(L, "'" + place(at) + "' takes " + wants + ", got " + describe(L, i));
}
template <class T> static void put(void* a, T v) { memcpy(a, &v, sizeof v); }
static void write_whole(lua_State* L, int i, void* a, int size, bool is_signed, const At& at) {
    int exact = 0;
    auto v = lua_type(L, i) == LUA_TNUMBER ? lua_tointegerx(L, i, &exact) : 0;
    auto lo = is_signed ? std::numeric_limits<int64_t>::min() >> (64 - size * 8) : 0;
    auto hi = size == 8 ? std::numeric_limits<int64_t>::max() : (int64_t)((1ull << (size * 8 - is_signed)) - 1);
    if (size == 8) lo = std::numeric_limits<int64_t>::min(); // big unsigned numbers are negative in Lua
    if (!exact || v < lo || v > hi)
        wrong(L, i, at,
            size == 8 ? "a whole number" : "a whole number from " + std::to_string(lo) + " to " + std::to_string(hi));
    memcpy(a, &v, size);
}
static std::string wanted_class(const KeelApi* api, KeelProp* p) {
    auto t = type_text(api, p);
    auto a = t.find('<'), b = t.rfind('>');
    auto c = a != t.npos && b > a ? t.substr(a + 1, b - a - 1) : std::string("Object");
    return t.starts_with("Class") || t.starts_with("SoftClass") ? "a class of the kind " + c
                                                                : "an object of the class " + c;
}
static void write(lua_State* L, int i, KeelProp* p, void* a, const KeelPropInfo& info, const At& at);
static void write_struct(lua_State* L, int i, KeelProp* p, void* a, const At& at) {
    auto api = of(L).api;
    if (lua_type(L, i) == LUA_TSTRING) {
        if (!api->text_set(p, a, check_text(L, i))) wrong(L, i, at, "a table such as {X=1, Y=2}");
        return;
    }
    if (!lua_istable(L, i)) wrong(L, i, at, "a table such as {X=1, Y=2}");
    luaL_checkstack(L, 6, nullptr);
    for (lua_pushnil(L); lua_next(L, i); lua_pop(L, 1)) {
        std::string name = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
        void* to = nullptr;
        auto f = name.empty() ? nullptr : api->field(p, a, name.c_str(), &to);
        if (!f) {
            std::vector<std::string> names;
            for (int k = 0;; ++k) {
                auto n = text([&](char* b, int c) { return api->member_name(p, k, b, c); });
                if (n.empty()) break;
                names.push_back(n);
            }
            std::string all;
            for (size_t k = 0; k < names.size() && k < 12; ++k) all += (k ? ", " : "") + names[k];
            if (names.size() > 12) all += ", ...";
            if (name.empty()) raise(L, "'" + place(at) + "' needs names in its table, not a list. It has: " + all);
            note_name(L, name);
            raise(L, "'" + place(at) + "' has no '" + name + "'." + suggest(names, name) + " It has: " + all);
        }
        write_value(L, lua_gettop(L), f, to, {name.c_str(), &at});
    }
}
static void write_array(lua_State* L, int i, KeelProp* p, void* a, const At& at) {
    auto api = of(L).api;
    if (!lua_istable(L, i)) wrong(L, i, at, "a list such as {1, 2, 3}");
    lua_Integer n = (lua_Integer)lua_rawlen(L, i);
    if (n > 1000000) raise(L, "'" + place(at) + "': the list is too long");
    luaL_checkstack(L, 4, nullptr);
    if (!n) {
        lua_pushnil(L);
        if (lua_next(L, i)) raise(L, "'" + place(at) + "' takes a list such as {1, 2, 3}, not a table with names");
    }
    void* data;
    int have;
    KeelProp* inner;
    KeelPropInfo e{};
    if (!api->array(p, a, &data, &have, &inner) || !api->prop_info(inner, &e))
        raise(L, "'" + place(at) + "' cannot be written");
    // The engine makes a list of the right length out of a text with neutral items; then they are filled in.
    auto k = kind(e.type);
    std::string item = k == Kind::Bool                                                              ? "False"
                       : k == Kind::Str || k == Kind::Text                                          ? "\"\""
                       : k == Kind::Struct || k == Kind::Array || k == Kind::Other                  ? "()"
                       : k == Kind::Float || k == Kind::Double || k == Kind::Int || k == Kind::UInt ? "0"
                                                                                                    : "None";
    std::string s = "(";
    for (lua_Integer x = 1; x <= n; ++x) {
        if (x > 1) s += ',';
        if (k == Kind::Enum) { // no name fits every enum, so it is the value itself
            lua_rawgeti(L, i, x);
            if (lua_type(L, -1) == LUA_TSTRING)
                s += check_text(L, -1);
            else
                s += "0";
            lua_pop(L, 1);
        } else
            s += item;
    }
    if (!api->text_set(p, a, (s + ")").c_str()) || !api->array(p, a, &data, &have, &inner) || have != n)
        raise(L, "'" + place(at) + "': the game did not accept a list of " + std::to_string(n));
    for (int x = 0; x < have; ++x) {
        if (x % 256 == 255) check_stop(L);
        lua_rawgeti(L, i, x + 1);
        write(L, lua_gettop(L), inner, (char*)data + (size_t)x * e.size, e, {nullptr, &at, x + 1});
        lua_pop(L, 1);
    }
}
static void write(lua_State* L, int i, KeelProp* p, void* a, const KeelPropInfo& info, const At& at) {
    auto api = of(L).api;
    auto type = lua_type(L, i);
    auto k = kind(info.type);
    switch (k) {
    case Kind::Bool:
        if (type != LUA_TBOOLEAN) wrong(L, i, at, "true or false");
        api->text_set(p, a, lua_toboolean(L, i) ? "True" : "False");
        return;
    case Kind::Float:
    case Kind::Double:
        if (type != LUA_TNUMBER) wrong(L, i, at, "a number");
        return k == Kind::Float ? put(a, (float)lua_tonumber(L, i)) : put(a, (double)lua_tonumber(L, i));
    case Kind::Int: return write_whole(L, i, a, info.size, true, at);
    case Kind::UInt: return write_whole(L, i, a, info.size, false, at);
    case Kind::Enum:
        if (type == LUA_TNUMBER) return write_whole(L, i, a, info.size, false, at);
        if (type != LUA_TSTRING)
            wrong(L, i, at,
                type_text(api, p) == "ByteProperty" ? "a whole number from 0 to 255" : "the name of a choice as text");
        if (!api->text_set(p, a, check_text(L, i))) wrong(L, i, at, "one of the choices of " + type_text(api, p));
        return;
    case Kind::Str:
    case Kind::Name:
    case Kind::Text: {
        if (type != LUA_TSTRING && type != LUA_TNUMBER) wrong(L, i, at, "a text");
        size_t n;
        lua_pushvalue(L, i); // a number is turned into a text in place, and i may still be needed
        std::string s = lua_tolstring(L, -1, &n);
        lua_pop(L, 1);
        if (s.size() != n) raise(L, "'" + place(at) + "': the text has a zero byte in it");
        if (k == Kind::Name) {
            if (s.size() > 1000) raise(L, "'" + place(at) + "': a name may have up to 1000 characters");
            if (s.empty()) s = "None";
            note_name(L, s);
        }
        if (!api->text_set(p, a, s.c_str())) wrong(L, i, at, "a text that fits " + type_text(api, p));
        return;
    }
    case Kind::Object:
    case Kind::Weak:
    case Kind::Soft:
    case Kind::Interface: {
        if (k == Kind::Soft && type == LUA_TSTRING) {
            if (!api->text_set(p, a, check_text(L, i))) wrong(L, i, at, "the path of an asset");
            return;
        }
        auto o = to_object(L, i);
        if (!o && type != LUA_TNIL) wrong(L, i, at, wanted_class(api, p));
        if (o && !api->alive(*o)) raise(L, "'" + place(at) + "': the object to put there no longer exists");
        if (o && !api->accepts(p, *o)) wrong(L, i, at, wanted_class(api, p));
        if (k == Kind::Object) return put(a, o ? o->ptr : nullptr);
        auto path = o ? text([&](char* b, int n) { return api->obj_path(*o, b, n); }) : std::string("None");
        if (!api->text_set(p, a, path.c_str())) wrong(L, i, at, wanted_class(api, p));
        return;
    }
    case Kind::Struct: return write_struct(L, i, p, a, at);
    case Kind::Array: return write_array(L, i, p, a, at);
    case Kind::Event: raise(L, "'" + place(at) + "' is an event of the game and cannot be set");
    case Kind::Other:
        if (type != LUA_TSTRING || !api->text_set(p, a, check_text(L, i)))
            wrong(L, i, at, "the engine's own notation for " + type_text(api, p) + " as text");
    }
}
void write_value(lua_State* L, int i, KeelProp* p, void* a, const At& at) {
    KeelPropInfo info{};
    of(L).api->prop_info(p, &info);
    if (info.array_dim <= 1) return write(L, i, p, a, info, at);
    if (!lua_istable(L, i) || (int)lua_rawlen(L, i) > info.array_dim)
        wrong(L, i, at, "a list of up to " + std::to_string(info.array_dim));
    for (int k = 0, n = (int)lua_rawlen(L, i); k < n; ++k) {
        lua_rawgeti(L, i, k + 1);
        write(L, lua_gettop(L), p, (char*)a + (size_t)k * info.size, info, {nullptr, &at, k + 1});
        lua_pop(L, 1);
    }
}

// ---------------------------------------------------------------- calling functions
enum : uint64_t { ConstParameter = 0x2 };
static bool gives_back(const KeelPropInfo& i) { return i.is_out && !i.is_return && !(i.flags & ConstParameter); }
static std::vector<std::string> parameters(const Frame& f) {
    std::vector<std::string> r;
    void* a;
    for (int k = 0; auto p = f.api->call_param(f.f, k, &a); ++k) r.push_back(prop_name(f.api, p));
    return r;
}
static std::string listed(const std::vector<std::string>& v) {
    std::string s;
    for (auto& x : v) s += (s.empty() ? "" : ", ") + x;
    return s.empty() ? "nothing" : s;
}
// {Damage = 5, Causer = x} names parameters. {X = 1, Y = 2} for a function whose first parameter is a struct is its value.
static bool names_parameters(lua_State* L, int i, const Frame& f) {
    if (!lua_istable(L, i)) return false;
    lua_pushnil(L);
    if (!lua_next(L, i)) { // {}: an empty list or struct if the function wants one
        void* a;
        KeelPropInfo info{};
        auto p = f.api->call_param(f.f, 0, &a);
        if (p) f.api->prop_info(p, &info);
        auto k = p ? kind(info.type) : Kind::Other;
        return k != Kind::Struct && k != Kind::Array;
    }
    bool text_keys = lua_type(L, -2) == LUA_TSTRING, known = false;
    lua_pop(L, 2);
    if (!text_keys) return false;
    void* a;
    for (lua_pushnil(L); lua_next(L, i); lua_pop(L, 1))
        if (lua_type(L, -2) == LUA_TSTRING && f.api->call_param_named(f.f, lua_tostring(L, -2), &a)) known = true;
    if (known) return true;
    KeelPropInfo info{};
    auto first = f.api->call_param(f.f, 0, &a);
    if (first) f.api->prop_info(first, &info);
    return !first || kind(info.type) != Kind::Struct;
}
static int call(lua_State* L) { // obj:Function(...)
    auto& s = of(L);
    auto api = s.api;
    const char* name = lua_tostring(L, lua_upvalueindex(1));
    auto o = to_object(L, 1);
    if (!o) return luaL_error(L, "write object:%s(...) with a colon, not a dot", name);
    if (!api->alive(*o))
        return luaL_error(L, "'%s' called on an object that no longer exists; check it with keel.valid", name);
    Frame f(api, *o, name);
    if (!f.f)
        raise(L, "there is no function '" + std::string(name) + "' on " + object_text(api, *o) + "." +
                     suggest(member_names(*o), name));
    int given = lua_gettop(L) - 1;
    void* a;
    if (given == 1 && names_parameters(L, 2, f)) {
        for (lua_pushnil(L); lua_next(L, 2); lua_pop(L, 1)) {
            std::string key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
            auto p = key.empty() || key == "ReturnValue" ? nullptr : api->call_param_named(f.f, key.c_str(), &a);
            if (!p) {
                note_name(L, key);
                auto all = parameters(f);
                raise(L, "'" + std::string(name) + "' has no parameter '" + (key.empty() ? describe(L, -2) : key) +
                             "'." + suggest(all, key) + " It takes: " + listed(all));
            }
            write_value(L, lua_gettop(L), p, a, {key.c_str()});
        }
    } else
        for (int k = 0; k < given; ++k) {
            auto p = api->call_param(f.f, k, &a);
            if (!p) {
                auto all = parameters(f);
                raise(L, "'" + std::string(name) + "' takes " + std::to_string(all.size()) + " arguments, got " +
                             std::to_string(given) + ". It takes: " + listed(all));
            }
            KeelPropInfo i{};
            api->prop_info(p, &i);
            if (lua_isnil(L, k + 2) && gives_back(i)) continue; // only a result, or left as it is
            auto arg = prop_name(api, p);
            write_value(L, k + 2, p, a, {arg.c_str()});
        }
    InGame game(s);
    bool ok = api->call_invoke(f.f);
    game.done(L);
    if (!ok) return luaL_error(L, "'%s' called on an object that no longer exists", name);
    int n = 0;
    if (auto p = api->call_param(f.f, -1, &a)) read_value(L, p, a), ++n;
    for (int k = 0; auto p = api->call_param(f.f, k, &a); ++k) {
        KeelPropInfo i{};
        api->prop_info(p, &i);
        if (!gives_back(i)) continue;
        luaL_checkstack(L, 4, nullptr);
        read_value(L, p, a);
        ++n;
    }
    return n;
}
static void push_function(lua_State* L, const char* name) { // one for every name, made when it is first used
    lua_rawgetp(L, LUA_REGISTRYINDEX, &methods_key);
    if (lua_getfield(L, -1, name) == LUA_TNIL) {
        lua_pop(L, 1);
        lua_pushstring(L, name);
        lua_pushcclosure(L, call, 1);
        lua_pushvalue(L, -1);
        lua_setfield(L, -3, name);
    }
    lua_remove(L, -2);
}

// ---------------------------------------------------------------- obj.Name
static const char* key_text(lua_State* L, const KeelObj& o) {
    if (lua_type(L, 2) != LUA_TSTRING)
        raise(L, "a property is asked for by its name, not by " + describe(L, 2) + " (on " + object_text(of(L).api, o) +
                     ")");
    return check_text(L, 2);
}
static void must_live(lua_State* L, const KeelObj& o, const char* name) {
    if (!of(L).api->alive(o))
        luaL_error(L, "'%s' used on an object that no longer exists; check it with keel.valid", name);
}
[[noreturn]] static void no_member(lua_State* L, const KeelObj& o, const char* name, const char* what) {
    note_name(L, name);
    raise(L, "there is no " + std::string(what) + " '" + name + "' on " + object_text(of(L).api, o) + "." +
                 suggest(member_names(o), name));
}
static int obj_get(lua_State* L) {
    auto& s = of(L);
    auto o = *(KeelObj*)luaL_checkudata(L, 1, Object);
    auto name = key_text(L, o);
    must_live(L, o, name);
    // which class has which function does not change, so it is looked up once
    auto cls = s.api->class_of(o);
    std::string id((const char*)&cls, sizeof cls);
    id += name;
    if (!s.functions.contains(id)) {
        void* a;
        if (auto p = s.api->prop(o, name, &a)) {
            KeelPropInfo i{};
            s.api->prop_info(p, &i);
            if (kind(i.type) == Kind::Event)
                luaL_error(
                    L, "'%s' is an event of the game and has no value; use keel.hook on the function it calls", name);
            return read_value(L, p, a), 1;
        }
        if (!Frame(s.api, o, name).f) no_member(L, o, name, "property or function");
        if (s.functions.size() > 100000) s.functions.clear();
        s.functions.insert(std::move(id));
    }
    push_function(L, name);
    return 1;
}
static int obj_set(lua_State* L) {
    auto o = *(KeelObj*)luaL_checkudata(L, 1, Object);
    auto name = key_text(L, o);
    must_live(L, o, name);
    void* a;
    auto p = of(L).api->prop(o, name, &a);
    if (!p) no_member(L, o, name, "property");
    write_value(L, 3, p, a, {name});
    return 0;
}
static int obj_equal(lua_State* L) {
    auto a = to_object(L, 1), b = to_object(L, 2);
    lua_pushboolean(L, a && b && same(*a, *b));
    return 1;
}
static int obj_text(lua_State* L) {
    auto o = *(KeelObj*)luaL_checkudata(L, 1, Object);
    auto api = of(L).api;
    auto s = api->alive(o) ? text([&](char* b, int n) { return api->obj_path(o, b, n); })
                           : "(an object that no longer exists)";
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

// ---------------------------------------------------------------- the 'call' of a hook
struct Hooked { // the call itself is over when the hook returns, however long a script keeps this
    int depth;
    uint32_t serial;
};
void push_call(lua_State* L, KeelCall* c) {
    auto& s = of(L);
    auto& h = s.hooked[s.depth - 1];
    h = {c, ++s.serial};
    *(Hooked*)lua_newuserdatauv(L, sizeof(Hooked), 0) = {s.depth - 1, h.serial};
    luaL_setmetatable(L, HookCall);
}
static KeelCall* check_call(lua_State* L) {
    auto u = (Hooked*)luaL_checkudata(L, 1, HookCall);
    auto& h = of(L).hooked[u->depth];
    if (!h.call || h.serial != u->serial)
        luaL_error(L, "this 'call' is over; it can only be used while the hook runs. Keep the values instead");
    return h.call;
}
static KeelProp* hooked_param(lua_State* L, KeelCall* c, void** a) {
    auto api = of(L).api;
    if (lua_isinteger(L, 2)) { // call[1], for functions whose parameters have no useful names
        auto n = lua_tointeger(L, 2);
        auto p = n > 0 && n < 1000 ? api->hook_arg(c, (int)n - 1, a) : nullptr;
        return p ? p : (luaL_error(L, "the hooked function has no parameter number %I", (LUAI_UACINT)n), nullptr);
    }
    std::string name = check_text(L, 2);
    if (name == "result") {
        auto p = api->hook_arg(c, -1, a);
        return p ? p : (luaL_error(L, "the hooked function returns nothing"), nullptr);
    }
    if (auto p = api->hook_arg_named(c, name.c_str(), a)) return p;
    note_name(L, name);
    std::vector<std::string> all;
    void* x;
    for (int k = 0; auto p = api->hook_arg(c, k, &x); ++k) all.push_back(prop_name(api, p));
    raise(L, "the hooked function has no parameter '" + name + "'." + suggest(all, name) + " It has: " + listed(all));
}
static int call_skip(lua_State* L) {
    auto c = check_call(L);
    if (c->post)
        return luaL_error(
            L, "call:skip() works only before the function has run, so not in the 'after' part of a hook");
    c->skip = 1;
    return 0;
}
static int call_get(lua_State* L) {
    auto c = check_call(L);
    if (lua_type(L, 2) == LUA_TSTRING) {
        std::string_view n = lua_tostring(L, 2);
        if (n == "self") return push_object(L, c->self), 1;
        if (n == "skip") return lua_pushcfunction(L, call_skip), 1;
    }
    void* a = nullptr;
    auto p = hooked_param(L, c, &a);
    read_value(L, p, a);
    return 1;
}
static int call_set(lua_State* L) {
    auto c = check_call(L);
    std::string name = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "parameter";
    if (name == "self") return luaL_error(L, "call.self cannot be changed");
    if (name == "skip") return luaL_error(L, "write call:skip()");
    void* a = nullptr;
    auto p = hooked_param(L, c, &a);
    write_value(L, 3, p, a, {name.c_str()});
    return 0;
}
static int call_count(lua_State* L) {
    auto c = check_call(L);
    void* a;
    int n = 0;
    while (of(L).api->hook_arg(c, n, &a)) ++n;
    lua_pushinteger(L, n);
    return 1;
}
static int call_text(lua_State* L) { return lua_pushliteral(L, "hook call"), 1; }

static void type(lua_State* L, const char* name, const luaL_Reg* functions) {
    luaL_newmetatable(L, name);
    luaL_setfuncs(L, functions, 0);
    lua_pushstring(L, name);
    lua_setfield(L, -2, "__metatable"); // what getmetatable shows instead of the real one
    lua_pop(L, 1);
}
void open_values(lua_State* L) {
    lua_newtable(L);
    lua_newtable(L);
    lua_pushliteral(L, "v");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &cache_key);
    lua_newtable(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &methods_key);
    const luaL_Reg object[] = {{"__index", obj_get}, {"__newindex", obj_set}, {"__eq", obj_equal},
        {"__tostring", obj_text}, {nullptr, nullptr}};
    const luaL_Reg hooked[] = {{"__index", call_get}, {"__newindex", call_set}, {"__len", call_count},
        {"__tostring", call_text}, {nullptr, nullptr}};
    type(L, Object, object);
    type(L, HookCall, hooked);
}
} // namespace script
