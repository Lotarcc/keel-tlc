#include "content.h"
#include "guard.h"
#include "hooks.h"
#include "internal.h"
#include "keel/keel.hpp"
#include "keel/version.h"
#include "menu.h"
#include "saves.h"
#include "script.h"
#include "util.h"
#include <shlobj.h>
#include <tlhelp32.h>
#include <algorithm>
#include <filesystem>
#include <mutex>
#include <set>

namespace fs = std::filesystem;
using namespace ue;
namespace host {
std::wstring root;
Options options;
std::vector<std::unique_ptr<KeelMod>> mods;
static std::vector<std::unique_ptr<KeelMod>> removed; // their folder is gone, but something may still point to them
std::map<std::string, std::string> disabled;
bool safe_mode;
static bool engine_started;
void log(int level, const std::string& s) { util::log("keel", level, s); }

uint64_t file_time(const std::wstring& p) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return 0;
    return (uint64_t)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime;
}
// Folder contents without exceptions: a drive that hiccups must not take Keel down.
template <class F> static void each_entry(const fs::path& dir, F f) {
    std::error_code ec;
    for (fs::directory_iterator i(dir, ec), end; !ec && i != end; i.increment(ec)) f(*i);
}

// ---------------------------------------------------------------- keel.ini
void read_options() {
    auto path = root + L"\\keel.ini";
    if (!file_time(path))
        util::write_file(path,
            "[keel]\n# For making mods: lets keelctl change things in the running game.\ndeveloper = false\n"
            "# How many copies of your saves to keep.\nsave_backups = 5\n");
    auto i = util::parse_ini("[keel]\n" + util::read_file(path)); // also right when the first line is left out
    settings::Setting yes{"developer", settings::Type::Toggle}, count{"save_backups", settings::Type::Number};
    count.min = 1, count.max = 100, count.step = 1;
    if (auto v = i["keel.developer"]; settings::check(yes, v)) options.developer = v == "true";
    if (auto v = i["keel.save_backups"]; settings::check(count, v)) options.save_backups = atoi(v.c_str());
}

// ---------------------------------------------------------------- events
std::vector<std::unique_ptr<Sub>> subs;
uint64_t next_id = 1;
double now_s;
KeelObj cur_world;
std::map<std::string, Shared> shared;
struct Posted {
    KeelMod* mod;
    int generation;
    KeelEventFn fn;
    void* user;
};
static std::mutex post_mu;
static std::vector<Posted> posted;

bool on_game(KeelMod* m, const char* fn) {
    if (GetCurrentThreadId() == game_thread) return true;
    util::log(
        m ? m->name : "keel", KEEL_LOG_ERROR, std::string(fn) + " was called from another thread; wrap it in post()");
    return false;
}
uint64_t subscribe(KeelMod* m, Kind k, void* f, void* u, Sub s) {
    if (!m || !f || !on_game(m, "registering a callback")) return 0;
    s.id = next_id++, s.mod = m, s.kind = k, s.fn = f, s.user = u;
    subs.push_back(std::make_unique<Sub>(std::move(s)));
    return subs.back()->id;
}
void post(KeelMod* m, KeelEventFn f, void* u) {
    std::lock_guard l(post_mu);
    posted.push_back({m, m->generation, f, u});
}

// ---------------------------------------------------------------- objects that are kept, objects that go with their mod
// Objects mods want kept in memory live in the game instance's own reference list, which the garbage collector follows.
static std::multimap<KeelMod*, KeelObj> kept, owned;
TArray<UObject*>* reference_list(FProperty** prop) {
    static KeelObj instance;
    if (!alive(instance)) {
        FName n;
        if (!find_name("GameInstance", n)) return nullptr;
        each_object([&](UObject* o) {
            if (!o->cls || (o->flags & (RF_CDO | RF_Archetype | RF_NotReady)) || !is_a(o->cls, n)) return true;
            instance = handle(o);
            return false;
        });
    }
    auto gi = alive(instance) ? (UObject*)instance.ptr : nullptr;
    auto p = gi ? find_prop(gi->cls, "ReferencedObjects") : nullptr;
    if (!p || prop_type(p) != "ArrayProperty") return nullptr;
    *prop = p;
    return (TArray<UObject*>*)((uint8_t*)gi + p->offset);
}
bool keep(KeelMod* m, KeelObj h) {
    FProperty* p;
    auto a = reference_list(&p);
    if (!a) return false;
    auto o = (UObject*)h.ptr;
    int slot = -1;
    for (int i = 0; i < a->num; ++i) {
        if (a->data[i] == o)
            slot = i;
        else if (!a->data[i] && slot < 0)
            slot = i;
    }
    if (slot < 0) { // let the engine allocate a longer list, then put the entries back
        std::vector<UObject*> old(a->data, a->data + a->num);
        std::string s = "(None";
        for (size_t i = 1; i < old.size() + 64; ++i) s += ",None";
        bool ok = text_set(p, a, s + ")") && a->num == (int)old.size() + 64;
        std::copy_n(old.begin(), (std::min)(old.size(), (size_t)a->num), a->data);
        if (!ok) return false;
        slot = (int)old.size();
    }
    a->data[slot] = o;
    for (auto [i, e] = kept.equal_range(m); i != e; ++i)
        if (i->second.ptr == h.ptr) return true;
    kept.emplace(m, h);
    return true;
}
void release(KeelMod* m, const KeelObj* only) {
    std::vector<void*> gone;
    for (auto [i, e] = kept.equal_range(m); i != e;) {
        if (!only || i->second.ptr == only->ptr)
            gone.push_back(i->second.ptr), i = kept.erase(i);
        else
            ++i;
    }
    if (gone.empty()) return;
    FProperty* p;
    auto a = reference_list(&p);
    if (!a) return;
    for (auto g : gone)
        if (std::none_of(kept.begin(), kept.end(), [&](auto& k) { return k.second.ptr == g; }))
            for (int i = 0; i < a->num; ++i)
                if (a->data[i] == g) a->data[i] = nullptr;
}
void own(KeelMod* m, KeelObj h) { owned.emplace(m, h); }
bool disown(KeelMod* m, KeelObj h) {
    if (!h.ptr) return owned.erase(m), true;
    size_t n = 0;
    for (auto [i, e] = owned.equal_range(m); i != e;)
        if (i->second.ptr == h.ptr)
            i = owned.erase(i), ++n;
        else
            ++i;
    return n;
}
static void destroy_owned(KeelMod* m) {
    std::vector<keel::Object> all;
    for (auto [i, e] = owned.equal_range(m); i != e; ++i) all.push_back(i->second);
    owned.erase(m);
    for (auto i = all.rbegin(); i != all.rend(); ++i)
        guard(nullptr, "cleaning up after a mod", [&] {
            try {
                if (!*i) return;
                if (i->is_a("Actor"))
                    i->call("K2_DestroyActor");
                else if (i->is_a("ActorComponent"))
                    i->call("K2_DestroyComponent", *i);
                else if (i->is_a("Widget"))
                    i->call("RemoveFromParent");
            } catch (const std::exception& e) {
                util::log(m->name, KEEL_LOG_WARN, std::string("clean-up: ") + e.what());
            }
        });
}

// ---------------------------------------------------------------- a mod's files
static KeelMod builtin; // Keel's own features use the same API as mods
KeelMod* find_mod(std::string_view n) {
    for (auto& m : mods)
        if (_stricmp(m->name.c_str(), std::string(n).c_str()) == 0) return m.get();
    return nullptr;
}
// The name is a key in disabled.ini and appears in the crash record.
static bool usable(const std::string& n) {
    return n.size() <= 60 && n.find_first_of("=;#[],") == n.npos && n != "keel" && n != "selftest";
}
static uint64_t code_time(const KeelMod& m) { // for scripts the newest of them
    if (m.has_dll) return file_time(m.dll);
    uint64_t t = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator i(m.dir, ec), end; !ec && i != end; i.increment(ec))
        if (i->path().extension() == ".lua") t = (std::max)(t, file_time(i->path().wstring()));
    return t;
}
static void report_mistakes(const KeelMod& m, const char* file, const std::vector<std::string>& all) {
    for (auto& s : all) util::log(m.name, KEEL_LOG_WARN, std::string(file) + ": " + s);
}
static void read_info(KeelMod* m) {
    std::error_code ec;
    fs::path d = m->dir;
    m->has_dll = fs::exists(m->dll, ec);
    m->has_script = !m->has_dll && fs::exists(d / "main.lua", ec);
    m->has_content = fs::is_directory(d / "content", ec);
    m->has_paks = fs::is_directory(d / "paks", ec);
    m->info_time = file_time(m->dir + L"\\mod.ini");
    m->info = manifest::read(util::read_file(m->dir + L"\\mod.ini"), m->name);
    report_mistakes(*m, "mod.ini", m->info.problems);
}
static uint64_t config_time(const KeelMod& m) {
    uint64_t r = 0;
    for (auto& p : {m.dir + L"\\config.ini", m.dir + L"\\settings.ini", m.user_cfg}) {
        std::error_code ec; // with the size: two changes within one tick of the clock have the same time
        auto size = fs::file_size(p, ec);
        r = r * 31 + file_time(p) + (ec ? 0 : size + 1);
    }
    return r;
}
static void merge_config(KeelMod* m) {
    m->cfg = m->defaults;
    for (auto& [k, v] : m->user) m->cfg[k] = v;
    for (auto& s : m->settings) // a value that makes no sense is as good as none
        if (auto& v = m->cfg[s.key]; !settings::check(s, v)) {
            if (!v.empty())
                util::log(m->name, KEEL_LOG_WARN,
                    "setting " + s.key + " = " + v + " does not fit, so " + s.value + " is used");
            v = s.value;
        }
}
static void read_config(KeelMod* m) {
    m->cfg_time = config_time(*m);
    std::vector<std::string> bad;
    m->settings = settings::parse(util::read_file(m->dir + L"\\settings.ini"), bad);
    report_mistakes(*m, "settings.ini", bad);
    m->defaults.clear();
    for (auto& s : m->settings) m->defaults[s.key] = s.value;
    for (auto& [k, v] : util::parse_ini(util::read_file(m->dir + L"\\config.ini"))) m->defaults[k] = v;
    m->user = util::parse_ini(util::read_file(m->user_cfg));
    merge_config(m);
}
static void config_changed(KeelMod* m) {
    for (size_t i = 0, k = subs.size(); i < k; ++i) {
        Sub* s = subs[i].get();
        if (s->kind == Config && s->mod == m && !s->dead && m->active)
            guard(m, "settings change", [&] { ((KeelEventFn)s->fn)(s->user); });
    }
}
std::string set_setting(KeelMod& m, const std::string& key, std::string value) {
    if (key.empty() || key.find_first_of("=;#[]\r\n") != key.npos || value.find_first_of("\r\n") != value.npos)
        return "that is not a usable setting";
    auto s = std::find_if(m.settings.begin(), m.settings.end(), [&](auto& x) { return x.key == key; });
    if (s != m.settings.end() && !settings::check(*s, value)) return "'" + value + "' does not fit " + s->name;
    auto old = m.user;
    if (auto d = m.defaults.find(key); d != m.defaults.end() && d->second == value)
        m.user.erase(key);
    else
        m.user[key] = value;
    if (m.user == old) return "";
    std::error_code ec;
    fs::create_directories(root + L"\\config", ec);
    if (!util::write_file(m.user_cfg, settings::write(m.user)))
        return m.user = old, "the settings file could not be written";
    m.cfg_time = config_time(m);
    merge_config(&m);
    config_changed(&m);
    return "";
}

// ---------------------------------------------------------------- mod lifecycle
static std::wstring disabled_path() { return root + L"\\state\\disabled.ini"; }
static bool save_disabled() {
    std::string s;
    for (auto& [n, r] : disabled) s += n + " = " + r + "\n";
    return util::write_file(disabled_path(), s);
}
static void drop_registrations(KeelMod* m) {
    release(m, nullptr);
    hooks::remove_owner(m);
    for (auto& s : subs)
        if (s->mod == m) s->dead = true;
    std::erase_if(shared, [&](auto& s) { return s.second.mod == m; });
    m->cleanup = false;
}
// once per load, also for a mod that crashed or was suspended: it may hold the player's input or a camera
static void say_goodbye(KeelMod* m) {
    if (!m->loaded) return destroy_owned(m); // it failed while starting, but may have made something already
    m->loaded = false;
    auto why = m->problem;
    if (m->module)
        for (auto n : {"keel_mod_unload", "keel_mod_exit"})
            if (auto f = (void (*)())GetProcAddress((HMODULE)m->module, n)) guard(m, "unload", [&] { f(); });
    if (m->has_script) guard(m, "unload", [&] { script::unload(m); });
    destroy_owned(m);
    if (!why.empty()) m->problem = why;
}
// A thread the mod started and did not wait for would run into nothing once its DLL is gone.
static bool has_threads(HMODULE module) {
    auto lo = (uint8_t*)module,
         hi = lo + ((IMAGE_NT_HEADERS*)(lo + ((IMAGE_DOS_HEADER*)lo)->e_lfanew))->OptionalHeader.SizeOfImage;
    using Query = LONG(NTAPI*)(HANDLE, int, void*, ULONG, ULONG*);
    static auto query = (Query)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
    HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (all == INVALID_HANDLE_VALUE || !query) return false;
    bool found = false;
    THREADENTRY32 t{sizeof t};
    for (BOOL ok = Thread32First(all, &t); ok && !found; ok = Thread32Next(all, &t)) {
        if (t.th32OwnerProcessID != GetCurrentProcessId()) continue;
        HANDLE h = OpenThread(THREAD_QUERY_INFORMATION, FALSE, t.th32ThreadID);
        if (!h) continue;
        uint8_t* start = nullptr;
        if (query(h, 9 /* ThreadQuerySetWin32StartAddress */, &start, sizeof start, nullptr) == 0)
            found = start >= lo && start < hi;
        CloseHandle(h);
    }
    CloseHandle(all);
    return found;
}
static void free_dll(KeelMod* m) {
    auto h = (HMODULE)std::exchange(m->module, nullptr);
    if (!h || m->faulted || m->detoured) return;
    if (!has_threads(h))
        FreeLibrary(h);
    else
        util::log(m->name, KEEL_LOG_WARN,
            "one of its threads still runs, so its old code stays in memory. Wait for your threads in KEEL_UNLOAD.");
}
static void unload(KeelMod* m) {
    if (!m->module && !m->loaded) return;
    say_goodbye(m);
    m->active = false;
    drop_registrations(m);
    ++m->generation;
    free_dll(m);
}
static std::string explain(DWORD error) {
    switch (error) {
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION: return "another program, perhaps an antivirus, is holding its DLL";
    case ERROR_MOD_NOT_FOUND: return "a DLL it needs is missing";
    case ERROR_PROC_NOT_FOUND: return "a DLL it needs is a different version";
    case ERROR_BAD_EXE_FORMAT: return "its DLL is not a 64-bit Windows DLL";
    case ERROR_VIRUS_INFECTED:
    case ERROR_VIRUS_DELETED: return "your antivirus blocked its DLL";
    }
    return "Windows error " + std::to_string(error);
}
static bool fail(KeelMod* m, const std::string& s) {
    m->problem = s;
    util::log(m->name, KEEL_LOG_ERROR, s);
    return false;
}
static bool started(KeelMod* m) {
    m->loaded = true;
    log(KEEL_LOG_INFO, "loaded " + m->info.name + (m->info.version.empty() ? "" : " " + m->info.version));
    return true;
}
static void fresh_start(KeelMod* m) {
    read_config(m);
    m->faulted = m->cleanup = m->detoured = false;
    m->problem.clear(), m->last_error.clear(), m->errors.clear();
    m->active = true;
}
static bool load_script(KeelMod* m) {
    std::string why;
    // a slip while editing leaves the version that runs alone
    if (m->active && !script::check(api(), m->dir, why)) return fail(m, why);
    unload(m);
    fresh_start(m);
    bool ok = false;
    if (!guard(m, "load", [&] { ok = script::load(m, api(), m->dir, why); })) return script::unload(m), false;
    if (ok) return started(m);
    destroy_owned(m);
    m->active = false;
    drop_registrations(m);
    return fail(m, why.empty() ? "its script could not be started" : why);
}
// On failure to load the new file, a running old version is left alone.
static bool load_dll(KeelMod* m) {
    static int serial;
    auto copy = root + L"\\state\\shadow\\" + util::widen(m->name) + L"." + std::to_wstring(++serial) + L".dll";
    auto held = [&](DWORD e) { // try again soon: a scanner lets go of a new file after a moment
        bool again = (e == ERROR_ACCESS_DENIED || e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION) &&
                     ++m->retries < 10;
        m->retry_at = again ? GetTickCount64() + 1000 : 0;
        if (!again) m->retries = 0;
        return fail(m, explain(e));
    };
    if (!CopyFileW(m->dll.c_str(), copy.c_str(), FALSE)) return held(GetLastError());
    HMODULE h = nullptr;
    DWORD err = 0;
    auto own_folder =
        AddDllDirectory(m->dir.c_str()); // the DLL runs from a copy, but what it brings along stays with it
    Blame blame(m->name);
    bool survived = guard(nullptr, "starting a mod's DLL", [&] {
        h = LoadLibraryExW(copy.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        err = GetLastError();
    });
    if (own_folder) RemoveDllDirectory(own_folder);
    if (!survived) return fail(m, "its DLL crashed while starting");
    if (!h) return held(err);
    m->retries = 0, m->retry_at = 0;
    auto version = (uint32_t (*)())GetProcAddress(h, "keel_mod_api");
    auto start = (int (*)(const KeelApi*, KeelMod*))GetProcAddress(h, "keel_mod_load");
    if (!version || !start || version() != KEEL_API_VERSION) {
        FreeLibrary(h);
        return fail(m, !version || !start ? "its DLL is not a Keel mod"
                                          : "it was made for a different generation of Keel; look for an update of it");
    }
    unload(m);
    fresh_start(m);
    m->module = h;
    int rc = 0;
    if (!guard(m, "load", [&] { rc = start(api(), m); })) return false;
    if (rc) {
        auto why = rc == 1                 ? "it needs a newer Keel"
                   : m->last_error.empty() ? "it refused to start (code " + std::to_string(rc) + ")"
                                           : m->last_error;
        // it may have started threads or made things before it gave up
        if (auto f = (void (*)())GetProcAddress(h, "keel_mod_exit")) guard(m, "unload", [&] { f(); });
        destroy_owned(m);
        m->active = false;
        drop_registrations(m);
        ++m->generation;
        free_dll(m);
        return fail(m, why);
    }
    return started(m);
}
bool load(KeelMod* m) {
    m->code_time = m->seen_time = code_time(*m);
    return m->has_script ? load_script(m) : load_dll(m);
}
static bool start(KeelMod* m) { // everything a mod brings
    if (m->has_content && !m->content_on) {
        m->content_on = true;
        static std::set<std::string> added; // it cannot be taken out again, so nothing may go in twice
        if (added.insert(m->name).second)
            content::add(m->name, m->dir);
        else
            m->content_old = true;
    }
    if (m->has_code()) return load(m);
    m->problem.clear();
    return true;
}

// ---------------------------------------------------------------- which mods run, and in which order
static void arrange() { // sorts the list into load order and says who cannot run
    std::vector<manifest::Candidate> all;
    for (auto& m : mods) all.push_back({&m->info, !disabled.count(m->name)});
    auto plan = manifest::resolve(all, *manifest::parse_version(KEEL_VERSION));
    std::vector<std::unique_ptr<KeelMod>> sorted;
    for (size_t i = 0; i < mods.size(); ++i) {
        auto& m = *mods[i];
        if (m.blocked && plan.blocked[i].empty()) m.problem.clear();
        if (!plan.blocked[i].empty() && m.problem != plan.blocked[i])
            util::log(m.name, KEEL_LOG_WARN, "not started: " + plan.blocked[i]);
        m.blocked = !plan.blocked[i].empty();
        if (m.blocked) m.problem = plan.blocked[i];
    }
    for (size_t i : plan.order) sorted.push_back(std::move(mods[i]));
    for (auto& m : mods)
        if (m) sorted.push_back(std::move(m));
    mods = std::move(sorted);
}
static bool wanted(const KeelMod& m) { return !disabled.count(m.name) && !m.blocked && !safe_mode; }
static void reconcile() { // stops what may no longer run, last first, then starts what now can
    for (size_t i = mods.size(); i-- > 0;)
        if (auto m = mods[i].get(); !wanted(*m) && (m->module || m->loaded)) unload(m), m->code_time = 0;
    for (size_t i = 0; i < mods.size(); ++i) {
        auto m = mods[i].get();
        if (wanted(*m) && !m->active && !m->code_time && (m->has_code() || (m->has_content && !m->content_on)))
            start(m);
    }
    write_status("running");
}
static std::unique_ptr<KeelMod> open_mod(const fs::path& dir) {
    auto m = std::make_unique<KeelMod>();
    auto n = dir.filename().wstring();
    m->name = util::narrow(n), m->dir = dir.wstring(), m->dir_utf8 = util::narrow(m->dir);
    m->dll = (dir / (n + L".dll")).wstring(), m->user_cfg = root + L"\\config\\" + n + L".ini";
    read_info(m.get());
    return m;
}
static bool look_for_mods() { // new folders, gone folders; true if there were any
    bool any = false;
    std::error_code ec;
    each_entry(root + L"\\mods", [&](const fs::directory_entry& d) {
        if (!d.is_directory(ec)) return;
        std::string name = util::narrow(d.path().filename().wstring());
        if (find_mod(name)) return;
        if (!usable(name)) {
            static std::set<std::string> told;
            if (told.insert(name).second)
                log(KEEL_LOG_ERROR,
                    "folder '" + name +
                        "' is skipped: a mod's name may have up to 60 characters and none of = ; # [ ] or a comma");
            return;
        }
        if (engine_started) { // perhaps still being unpacked: two looks have to agree
            static std::map<std::string, uint64_t> seen;
            uint64_t now = 1;
            for (auto i = fs::recursive_directory_iterator(d.path(), ec), end = decltype(i)(); !ec && i != end;
                i.increment(ec))
                now = now * 31 + file_time(i->path().wstring()) + (i->is_directory(ec) ? 0 : i->file_size(ec));
            if (std::exchange(seen[name], now) != now) return;
        }
        auto m = open_mod(d.path());
        if (!m->has_code() && !m->has_content && !m->has_paks) return; // perhaps still being copied
        read_config(m.get());
        mods.push_back(std::move(m));
        any = true;
    });
    for (size_t i = 0; i < mods.size();) {
        if (file_time(mods[i]->dir) || GetLastError() == ERROR_SHARING_VIOLATION) {
            ++i;
            continue;
        }
        if (engine_started) unload(mods[i].get());
        removed.push_back(std::move(mods[i])), mods.erase(mods.begin() + i);
        any = true;
    }
    return any;
}
static void follow_changes() { // of mods that are there already
    bool other = false;
    for (size_t i = 0; i < mods.size(); ++i) {
        auto m = mods[i].get();
        if (m->has_code()) {
            uint64_t t = code_time(*m);
            if (t && t != m->code_time && (m->code_time || wanted(*m))) {
                if (t != m->seen_time)
                    m->seen_time = t; // changed: wait until two looks agree and the writer let go of it
                else if (HANDLE f = CreateFileW((m->has_dll ? m->dll : m->dir + L"\\main.lua").c_str(), GENERIC_READ,
                             FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
                    f != INVALID_HANDLE_VALUE) {
                    CloseHandle(f);
                    read_info(m); // an update brings its own mod.ini
                    if (wanted(*m)) log(KEEL_LOG_INFO, "reloading " + m->name), load(m), write_status("running");
                }
            }
        }
        if (file_time(m->dir + L"\\mod.ini") != m->info_time) read_info(m), other = true;
        if (config_time(*m) != m->cfg_time) {
            auto before = m->cfg;
            read_config(m);
            if (m->cfg != before) config_changed(m);
        }
    }
    if (other) arrange(), reconcile();
}
// Looks at the folders only when Windows says that something in them changed, and for a moment after that.
static void watch() {
    static HANDLE bell[2]{INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE};
    static uint64_t next, until;
    uint64_t t = GetTickCount64(); // real time, so it works while the game is paused
    if (t < next) return;
    next = t + 250;
    const std::wstring dirs[2]{root + L"\\mods", root + L"\\config"};
    for (int i = 0; i < 2; ++i) {
        if (bell[i] == INVALID_HANDLE_VALUE)
            until = t + 1000, // something may have changed before the watch began
                bell[i] = FindFirstChangeNotificationW(dirs[i].c_str(), TRUE,
                    FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE |
                        FILE_NOTIFY_CHANGE_SIZE);
        else if (WaitForSingleObject(bell[i], 0) == WAIT_OBJECT_0)
            until = t + 2000, FindNextChangeNotification(bell[i]);
    }
    for (auto& m : mods)
        if (m->retry_at && t >= m->retry_at && wanted(*m)) m->retry_at = 0, load(m.get());
    if (t > until && bell[0] != INVALID_HANDLE_VALUE) return;
    follow_changes();
    if (look_for_mods()) arrange(), reconcile();
}

// ---------------------------------------------------------------- starting up
void survey() { // before the engine runs: who is there, who may run
    disabled = util::parse_ini(util::read_file(disabled_path()));
    std::error_code ec;
    for (auto d : {L"\\mods", L"\\config"}) fs::create_directories(root + d, ec);
    if (*previous_mod()) {
        disabled[previous_mod()] = std::string("the game died while running it (") + previous_what() + ")";
        save_disabled();
        log(KEEL_LOG_WARN, std::string(previous_mod()) + " was running when the last session died, so it is switched "
                                                         "off. Switch it on again in the Mods menu when you like.");
    } else if (previous_start_failed()) {
        safe_mode = true;
        log(KEEL_LOG_WARN, "the last session died while starting: safe mode, no mods this time");
    }
    look_for_mods();
    arrange();
}
static std::wstring copies, copy_now; // where this profile's copies are, and which one has the saves of this start
static std::set<std::string> running_now() {
    std::set<std::string> on;
    for (auto& m : mods)
        if (wanted(*m)) on.insert(m->name);
    return on;
}
void back_up_saves() {
    auto who = saves::profile();
    auto from = saves::folder(who);
    std::error_code ec;
    if (!fs::is_directory(from, ec)) // a new player, or a place we do not know
        return log(KEEL_LOG_WARN,
            "no saves to back up in " + util::narrow(who) + "\\SaveGames" + (ec ? ": " + ec.message() : ""));
    copies = root + L"\\state\\saves\\" + who;
    auto c = saves::backup(from, copies, running_now(), saves::stamp(), options.save_backups);
    if (c.name.empty()) return;
    copy_now = util::widen(c.name);
    log(KEEL_LOG_INFO, c.fresh ? "saves backed up: keel\\state\\saves\\" + util::narrow(who) + "\\" + c.name
                               : "saves: the copy " + c.name + " is up to date");
}
void prepare_content() {
    std::set<std::wstring> want;
    for (auto& m : mods)
        if (m->has_paks && wanted(*m)) want.insert(util::widen(m->name)), m->paks_on = true;
    content::link_paks(root, want);
}
void start_mods() {
    builtin.name = "keel", builtin.active = true;
    keel::api = api(), keel::self = &builtin;
    if (!previous_own_fault()) keel::detail::safely([] { menu::start(); });
    hooks::invoke = [](const hooks::Entry& e, KeelHookFn f, KeelCall* c) {
        auto m = (KeelMod*)e.owner;
        if (m->active) guard(m, "function hook", [&] { f(e.user, c); });
    };
    std::error_code ec;
    fs::remove_all(root + L"\\state\\shadow", ec);
    fs::create_directories(root + L"\\state\\shadow", ec);
    for (auto& m : mods)
        if (auto i = disabled.find(m->name); i != disabled.end() && i->second != "by you")
            m->problem = i->second;
        else if (safe_mode)
            m->problem = "not started: safe mode";
    engine_started = true;
    if (!copies.empty()) saves::set_mods(copies, running_now());
    reconcile();
}

const std::vector<std::unique_ptr<KeelMod>>& all_mods() { return mods; }
bool enabled(const KeelMod& m) { return !disabled.count(m.name); }
bool running(const KeelMod& m) {
    return wanted(m) && (!m.has_code() || m.active) && (!m.has_content || m.content_on) && (!m.has_paks || m.paks_on);
}
bool needs_restart(const KeelMod& m) {
    bool on = wanted(m);
    return (m.has_paks && m.paks_on != on) || (m.has_content && m.content_on && (!on || m.content_old));
}
std::string status(const KeelMod& m) {
    std::string r = !enabled(m) ? "off" : m.blocked || safe_mode || (m.has_code() && !m.active) ? "stopped" : "running";
    auto why = m.problem.empty() && enabled(m) ? content::problem(m.name) : m.problem;
    if (needs_restart(m)) r += ", restart the game to finish";
    return why.empty() ? r : r + "  (" + why + ")";
}
std::string set_enabled(KeelMod& m, bool on) {
    auto old = disabled;
    if (on) {
        std::vector<KeelMod*> todo{&m}; // together with what it needs, if the player had only switched that off
        while (!todo.empty()) {
            auto x = todo.back();
            todo.pop_back();
            if (x != &m && !disabled.count(x->name)) continue;
            disabled.erase(x->name), x->code_time = 0, x->problem.clear();
            for (auto& n : x->info.needs)
                if (auto d = find_mod(n.id); d && disabled.count(d->name) && disabled[d->name] == "by you")
                    todo.push_back(d);
        }
    } else
        disabled[m.name] = "by you", m.problem.clear();
    if (!save_disabled()) return disabled = old, "the choice could not be saved: is the game folder write-protected?";
    auto self = &m; // arrange() moves the pointers around, not the mods
    arrange();
    reconcile();
    return on && !running(*self) && !needs_restart(*self) ? self->problem : "";
}

// ---------------------------------------------------------------- status for the tools
std::string game_build() {
    static std::string known;
    if (!known.empty() || !engine_started || GetCurrentThreadId() != game_thread) return known;
    try { // as the game writes it in a corner of the screen: 0.12.0.656598
        auto lib = keel::statics("VoyageBlueprintLibrary");
        known = lib.call<std::string>("GetProjectVersion");
        if (int n = lib.call<int>("GetBuildNumber"); n > 0 && known.find(std::to_string(n)) == known.npos)
            known += "." + std::to_string(n);
    } catch (const std::exception&) {}
    return known;
}
void write_status(const char* phase, const std::string& problem) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char now[32];
    snprintf(
        now, sizeof now, "%04d-%02d-%02dT%02d:%02d:%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    auto line = [](std::string s) {
        std::replace(s.begin(), s.end(), '\n', ' ');
        return s + "\n";
    };
    std::string s = "[keel]\nversion = " KEEL_VERSION "\nbuild = " + line(game_build()) + "phase = " + phase +
                    "\nproblem = " + line(problem) + "safe_mode = " + (safe_mode ? "true" : "false") +
                    "\npid = " + std::to_string(GetCurrentProcessId()) + "\ntime = " + now + "\n";
    for (auto& m : mods) {
        auto state = status(*m);
        auto why = m->problem.empty() && enabled(*m) ? content::problem(m->name) : m->problem;
        s += "\n[mod." + m->name + "]\nversion = " + line(m->info.version) +
             "state = " + (needs_restart(*m) ? "restart" : state.substr(0, state.find_first_of(", "))) +
             "\nproblem = " + line(why);
    }
    util::write_file(root + L"\\state\\status.ini", s);
}
void stopped(const std::string& why) {
    log(KEEL_LOG_ERROR, "stopped, the game is untouched: " + why);
    starting(nullptr);
    write_status("stopped", why);
    // what is saved from now on is saved without the mods, so the copy from before must outlive the coming ones
    if (!copy_now.empty() && saves::had_mods(copies)) saves::set_apart(copies, copy_now), saves::set_mods(copies, {});
    if (std::none_of(mods.begin(), mods.end(), [](auto& m) { return wanted(*m); })) return;
    auto exe = (uint8_t*)GetModuleHandleW(nullptr);
    auto stamp =
        std::to_string(((IMAGE_NT_HEADERS*)(exe + ((IMAGE_DOS_HEADER*)exe)->e_lfanew))->FileHeader.TimeDateStamp);
    auto told = root + L"\\state\\told.txt"; // once for every version of the game
    if (util::read_file(told) == stamp) return;
    util::write_file(told, stamp);
    bool paks = std::any_of(mods.begin(), mods.end(), [](auto& m) { return m->paks_on; });
    std::wstring text =
        L"Keel does not know this version of the game yet, so your mods are off for now. The game itself runs as "
        L"usual.\n\n"
        L"Your saves were copied to keel\\state\\saves first. Saving without mods can remove what they added, so it is "
        L"best to wait for an update of Keel before you play a save that uses them.";
    if (paks)
        text +=
            L"\n\nMods with .pak files are loaded by the game itself and are still on. If the game has trouble with "
            L"them, switch them off in Keel Manager.";
    MessageBoxW(nullptr, text.c_str(), L"Keel", MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
}

// ---------------------------------------------------------------- frame
static KeelObj find_world() {
    static KeelObj eng;
    if (!alive(eng)) eng = handle(game_engine());
    if (!eng.ptr) return {};
    auto o = (UObject*)eng.ptr;
    auto v = find_prop(o->cls, "GameViewport");
    if (!v) return {};
    auto vp = *(UObject**)((uint8_t*)o + v->offset);
    if (!vp) return {};
    auto w = find_prop(vp->cls, "World");
    return w ? handle(*(UObject**)((uint8_t*)vp + w->offset)) : KeelObj{};
}
static void poll_keys() {
    static std::map<int, bool> down;
    std::set<int> hit, want;
    for (auto& s : subs)
        if (s->kind == Key && !s->dead) want.insert(s->vk);
    if (want.empty()) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    auto held = [front = pid == GetCurrentProcessId()](int k) { return front && (GetAsyncKeyState(k) & 0x8000); };
    for (int k : want) {
        if (k == KEEL_KEY_WHEEL_UP || k == KEEL_KEY_WHEEL_DOWN) { // Windows has no key for it, the game does
            keel::detail::safely([&] {
                auto c = keel::player_controller();
                if (c && c.call<bool>(
                             "WasInputKeyJustPressed", k == KEEL_KEY_WHEEL_UP ? "MouseScrollUp" : "MouseScrollDown"))
                    hit.insert(k);
            });
            continue;
        }
        bool d = held(k);
        if (d && !down[k]) hit.insert(k);
        down[k] = d;
    }
    if (hit.empty()) return;
    int mod = (held(VK_CONTROL) ? KEEL_MOD_CTRL : 0) | (held(VK_SHIFT) ? KEEL_MOD_SHIFT : 0) |
              (held(VK_MENU) ? KEEL_MOD_ALT : 0);
    each(Key, "key press", [&](Sub& s) {
        if (hit.count(s.vk) && s.modifiers == mod) ((KeelEventFn)s.fn)(s.user);
    });
}
static void run_posted() {
    std::vector<Posted> q;
    {
        std::lock_guard l(post_mu);
        q.swap(posted);
    }
    for (auto& p : q)
        if (p.mod->active && p.mod->generation == p.generation) guard(p.mod, "posted call", [&] { p.fn(p.user); });
}
// The game is asked to save, waits a few frames, and reads where the player is in the tenth. Measured in build 0.12.0.656598.
static void follow_saving() {
    enum { WriteFrame = 10 };
    static keel::Object games;
    static int frames;
    if (std::none_of(subs.begin(), subs.end(), [](auto& s) { return s->kind == Save && !s->dead; })) return;
    bool now = false;
    guard(nullptr, "watching for saves", [&] {
        try {
            if (!games && !(games = keel::find_first("VoyageGameStateSubsystem"))) return;
            now = games.call<bool>("HasPendingSaveGame");
        } catch (const std::exception&) {}
    });
    auto tell = [](int stage) {
        each(Save, "saving", [&](Sub& s) {
            if (s.stage == stage) ((KeelEventFn)s.fn)(s.user);
        });
    };
    if (now && ++frames == 1) tell(KEEL_SAVE_BEGIN);
    if (now && frames == WriteFrame) tell(KEEL_SAVE_WRITE);
    if (!now && std::exchange(frames, 0)) tell(KEEL_SAVE_END);
}
// The convention of DML and UE4SS for Blueprint mods: Name.pak or Name_P.pak holds /Game/Mods/Name/ModActor.
static std::vector<std::string> logic_mods(const KeelMod& m) {
    std::vector<std::string> r;
    std::error_code ec;
    for (auto i = fs::recursive_directory_iterator(fs::path(m.dir) / "paks", ec), end = decltype(i)(); !ec && i != end;
        i.increment(ec)) {
        if (_wcsicmp(i->path().extension().c_str(), L".pak")) continue;
        auto n = util::narrow(i->path().stem().wstring());
        if (n.ends_with("_P")) n.resize(n.size() - 2);
        r.push_back("/Game/Mods/" + n + "/ModActor.ModActor_C");
    }
    return r;
}
static bool in_world(const keel::Object& cls) { // an actor of exactly this class
    auto name = cls.name();
    for (auto& a : keel::find_all(name.c_str()))
        if (a.cls() == cls && a.path().starts_with(keel::world().path())) return true;
    return false;
}
// Blueprint mods: the actors that a mod.ini names or that follow the convention, once for every world the player enters.
static void spawn_actors() {
    struct Seen {
        KeelObj world;
        uint64_t since;
        bool done;
    };
    static std::map<std::pair<KeelMod*, int>, Seen> seen;
    static uint64_t next;
    uint64_t t = GetTickCount64();
    if (t < next || !alive(cur_world)) return;
    next = t + 500;
    for (size_t i = 0; i < mods.size(); ++i) {
        auto m = mods[i].get();
        if ((m->info.actors.empty() && !m->paks_on) || !running(*m)) continue;
        guard(m, "spawning its actor", [&] {
            try {
                if (!keel::player_pawn()) return;
                auto& in = seen[{m, m->generation}];
                if (in.world.ptr != cur_world.ptr || in.world.index != cur_world.index ||
                    in.world.name != cur_world.name)
                    in = {cur_world, t, false};
                // a while after the others: one that another loader has started must not run twice
                if (in.done || t - in.since < 3000) return;
                in.done = true;
                bool named = !m->info.actors.empty();
                for (auto& a : named ? m->info.actors : logic_mods(*m)) {
                    auto cls = keel::load(a);
                    if (!cls || !cls.is_a("Class")) {
                        if (named) throw keel::Error("there is no Blueprint " + a);
                        continue; // a pak that only has pictures or items
                    }
                    if (in_world(cls)) {
                        util::log(m->name, KEEL_LOG_INFO, a + " was already started by another loader");
                        continue;
                    }
                    auto actor = keel::spawn(cls, keel::Transform());
                    own(m, actor.raw());
                    for (auto f : {"PreBeginPlay", "PostBeginPlay"}) // events that UE4SS calls, if the mod has them
                        if (find_function((UObject*)actor.raw().ptr, f)) actor.call(f);
                    util::log(m->name, KEEL_LOG_INFO, "started " + a);
                }
            } catch (const std::exception& e) { fail(m, e.what()); }
        });
    }
}
void tick(float dt) {
    // a hooked function is ticking the engine itself; its callbacks are still on the stack
    if (hooks::depth) return;
    count_frame();
    static int frames;
    now_s += dt;
    if (++frames == 300) starting(nullptr), write_status("running");
    for (size_t i = 0; i < mods.size(); ++i)
        if (auto m = mods[i].get(); m->cleanup) say_goodbye(m), drop_registrations(m), write_status("running");
    run_posted();
    if (KeelObj w = find_world(); w.ptr != cur_world.ptr || w.index != cur_world.index || w.name != cur_world.name) {
        cur_world = w;
        each(World, "world change", [&](Sub& s) { ((KeelWorldFn)s.fn)(s.user, w); });
    }
    poll_keys();
    each(Timer, "timer", [&](Sub& s) {
        if (now_s < s.due) return;
        s.dead = true;
        ((KeelEventFn)s.fn)(s.user);
    });
    each(Tick, "tick", [&](Sub& s) { ((KeelTickFn)s.fn)(s.user, dt); });
    spawn_actors();
    follow_saving(); // after the ticks: what a mod places every frame has been placed
    answer_requests();
    if (builtin.active) {
        guard(&builtin, "content", [] { keel::detail::safely([] { content::tick(now_s); }); });
        guard(&builtin, "mods menu", [] { keel::detail::safely([] { menu::tick(now_s); }); });
    }
    hooks::maintain(2048);
    watch();
    std::erase_if(subs, [](auto& s) { return s->dead; });
}
void notify(const std::string& who, const std::string& text, float seconds) {
    if (builtin.active) return menu::notify(who, text, seconds);
    util::log(who, KEEL_LOG_WARN, text); // still starting, or given up: nothing can be drawn
}
} // namespace host
