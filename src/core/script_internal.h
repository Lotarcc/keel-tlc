// Shared between the parts of script*.cpp.
#pragma once
#include "keel/keel_api.h"
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
#include <windows.h>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace script {
enum : size_t { MaxMemory = 256u << 20, MaxText = 16u << 20 };
enum { MaxDepth = 16, MaxSlots = 2000 };
struct Limits {                        // the tests are less patient
    uint64_t load = 5000, call = 1000; // milliseconds
    size_t names = 20000;
};
extern Limits limits;

enum class Stop {
    No,
    Time,  // it ran too long
    Crash, // something it called crashed, and its state cannot be trusted any more
    Off,   // the mod was unloaded while this was running
};

struct State { // one mod
    KeelMod* mod = nullptr;
    const KeelApi* api = nullptr;
    std::wstring dir;
    HANDLE heap = nullptr; // everything Lua allocates, so that it can be freed whatever state it is in
    size_t used = 0;
    // A callback can run while another one is waiting for the game. Each level has a Lua thread of its own: after a
    // crash in an inner one, the outer one can still be ended properly.
    lua_State* thread[MaxDepth]{};
    struct {
        KeelCall* call;
        uint32_t serial;
    } hooked[MaxDepth]{}; // what the 'call' objects of the scripts point to
    uint32_t serial = 0;
    int depth = 0;
    bool loading = false;
    bool doomed = false; // unloaded; freed when the last callback has returned
    Stop stop = Stop::No;
    std::string stop_text; // where that was noticed
    // The time limit counts the script's own time, and a tenth of what the game needs for the script.
    uint64_t limit = 0, spent = 0, since = 0, deadline = 0;
    bool paused = true;
    std::vector<int> goodbyes;
    int slots = 0;
    std::unordered_map<std::string, size_t> remembered; // key and size of its value
    std::unordered_set<std::string> new_names, functions, told;

    ~State();
    bool over(); // must the script end now?
    void go_on(uint64_t in_game = 0);
    void pause();
};
State& of(lua_State*);
extern State* running; // whose script is at work now, or nullptr

// ---------------------------------------------------------------- running scripts
// Ends the running script. Its own pcall cannot catch this.
[[noreturn]] void raise_stop(lua_State*);
inline void check_stop(lua_State* L) {
    if (of(L).over()) raise_stop(L);
}
// The game works for the script: its clock stands still. Call done() when the game is back.
class InGame {
    State& s;
    uint64_t from;

public:
    explicit InGame(State& state) : s(state), from(GetTickCount64()) { s.pause(); }
    void done(lua_State* L) {
        s.go_on(GetTickCount64() - from);
        check_stop(L);
    }
};
// Runs body(L), which finds arg as a light userdata at index 1, with all protection. The error text if it failed.
bool run(State&, lua_CFunction body, void* arg, std::string& error);
int on_error(lua_State*); // message handler: adds where it happened

// ---------------------------------------------------------------- the pieces
int open_string(lua_State*); // Lua's own libraries, with an eye on the clock
int open_table(lua_State*);
void open_sandbox(lua_State*); // everything else a script may use of plain Lua
void open_values(lua_State*);
void open_keel(lua_State*); // leaves the table on the stack

bool read_file(const State&, std::string name, std::string& out, std::string& why); // inside the mod's folder only
void compile(lua_State*, const std::string& text, const std::string& name); // leaves the function, or raises an error

// ---------------------------------------------------------------- values
template <class F> std::string text(F f) { // for the functions of the API that copy a text out
    char small[256];
    int n = f(small, (int)sizeof small);
    if (n < 0) return {};
    if (n < (int)sizeof small) return std::string(small, n);
    std::string s(n + 1, 0);
    n = f(s.data(), n + 1);
    s.resize(n < 0 ? 0 : (std::min)((size_t)n, s.size() - 1));
    return s;
}
struct Frame { // an outgoing call
    const KeelApi* api;
    KeelFrame* f;
    Frame(const KeelApi* a, KeelObj o, const char* function) : api(a), f(a->call_begin(o, function)) {}
    Frame(const Frame&) = delete;
    Frame& operator=(const Frame&) = delete;
    ~Frame() {
        if (f) api->call_end(f);
    }
};
struct At { // where a value goes, for messages: Location.X
    const char* name;
    const At* in = nullptr;
    int index = 0; // of a list, from 1
};
void push_object(lua_State*, KeelObj);           // nil for none
const KeelObj* to_object(lua_State*, int index); // nullptr if it is something else
KeelObj check_object(lua_State*, int index);     // alive, or an error
void read_value(lua_State*, KeelProp*, void* address);
void write_value(lua_State*, int index, KeelProp*, void* address, const At&);
void push_call(lua_State*, KeelCall*);
std::string describe(lua_State*, int index); // for messages: the text "abc"
std::string object_text(const KeelApi*, KeelObj);
const char* check_text(lua_State*, int index);  // without a zero byte in it
void note_name(lua_State*, const std::string&); // the game never forgets a name it was asked for
std::string suggest(const std::vector<std::string>& names, std::string_view wrong); // " Did you mean 'x'?" or nothing
std::vector<std::string> member_names(KeelObj);                                     // properties and functions
} // namespace script
