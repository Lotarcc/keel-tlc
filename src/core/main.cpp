// Keel core: waits for the engine, checks that this build matches, then runs from the game's own frame.
#include "engine.h"
#include "hooks.h"
#include "host.h"
#include "util.h"
#include "keel/version.h"
#include <windows.h>
#include <filesystem>

using namespace ue;
static void logm(int l, const std::string& s) { util::log("keel", l, s); }
using TickFn = void (*)(UObject*, float, bool);
static TickFn engine_tick;
static enum { Fresh, Running, Dead } mode;

static void on_engine_tick(UObject* self, float dt, bool idle) {
    if (mode == Fresh) {
        game_thread = GetCurrentThreadId();
        std::string why;
        bool ok = false;
        if (!(dt >= 0 && dt < 3600))
            why = "the engine tick slot does not look right";
        else if (!host::guard(nullptr, "startup checks", [&] { ok = self_test(why) && hooks::init(why); })) {
            ok = false;
            why = "startup checks crashed";
        }
        mode = ok ? Running : Dead;
        if (ok) {
            logm(KEEL_LOG_INFO, "running");
            host::start_pipe();
            if (!host::guard(nullptr, "mod startup", [] { host::start_mods(); })) mode = Dead;
        } else {
            host::stopped(why);
        }
    }
    if (mode == Running && !host::guard(nullptr, "Keel frame", [&] { host::tick(dt); })) {
        mode = Dead;
        logm(KEEL_LOG_ERROR, "Keel itself failed and has stopped for this session");
        host::write_status("stopped", "Keel itself failed; see keel.log");
    }
    engine_tick(self, dt, idle);
}
static bool readable_guard(void (*f)(void*), void* a) {
    __try {
        f(a);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

extern "C" __declspec(dllexport) void keel_start() {
    static LONG started; // two starters in the game folder must not make two of us
    if (InterlockedExchange(&started, 1)) return;
    HMODULE me;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        (LPCWSTR)&keel_start, &me);
    std::wstring p(32768, 0);
    p.resize(GetModuleFileNameW(me, p.data(), (DWORD)p.size()));
    host::root = std::filesystem::path(p).parent_path().wstring();
    std::error_code ec;
    std::filesystem::create_directories(host::root + L"\\state", ec);
    util::log_open(host::root + L"\\keel.log");
    host::open_ledger();
    host::starting("files");
    auto step = [](const char* what, void (*f)()) { // each of them can fail without taking the others along
        try {
            f();
        } catch (const std::exception& e) { logm(KEEL_LOG_ERROR, std::string(what) + ": " + e.what()); }
    };
    step("keel.ini", host::read_options);
    step("looking for mods", host::survey);
    host::starting("paks"); // first, because the engine does not wait for us before it looks for them
    step("paks", host::prepare_content);
    host::starting("files");
    step("saves", host::back_up_saves);
    host::write_status("starting");
    host::starting("engine");
    auto mod = (uint8_t*)GetModuleHandleW(nullptr);
    auto nt = (IMAGE_NT_HEADERS*)(mod + ((IMAGE_DOS_HEADER*)mod)->e_lfanew);
    char b[128];
    snprintf(b, sizeof b, "Keel " KEEL_VERSION " starting; game executable %08lX, image 0x%lX",
        nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage);
    logm(KEEL_LOG_INFO, b);
    struct Ctx {
        uint8_t* mod;
        std::string why;
        bool found = false, ok = false;
        UObject* engine = nullptr;
    } c{mod};
    int mismatches = 0;
    // the engine is still building itself while we look, so reads are guarded
    for (uint64_t t0 = GetTickCount64();; Sleep(250)) {
        readable_guard(
            [](void* q) {
                auto& c = *(Ctx*)q;
                c.ok = false;
                if (!c.found) c.found = discover(c.mod, c.why);
                if (c.found) c.ok = verify(c.why) && (c.engine = game_engine()) != nullptr;
            },
            &c);
        if (c.ok) break;
        // While the engine is still starting, a half-built class can look wrong, so it has to look wrong for a while.
        mismatches = c.why.starts_with("MISMATCH") ? mismatches + 1 : 0;
        if (mismatches == 12)
            return host::stopped("this version of the game is not known yet (" + c.why.substr(10) + ")");
        if (GetTickCount64() - t0 > 600000)
            return host::stopped("the engine was not recognised after 10 minutes (" + c.why + ")");
    }
    snprintf(b, sizeof b, "engine found: names +0x%llX objects +0x%llX opcodes +0x%llX",
        (long long)((uint8_t*)g.names - mod), (long long)((uint8_t*)g.objects - mod),
        (long long)((uint8_t*)g.natives - mod));
    logm(KEEL_LOG_INFO, b);
    host::starting("mods");
    void** slot = &c.engine->vt[VT_EngineTick];
    DWORD old;
    engine_tick = (TickFn)*slot;
    if (!VirtualProtect(slot, 8, PAGE_READWRITE, &old)) { return host::stopped("the engine's tick cannot be reached"); }
    InterlockedExchangePointer(slot, (void*)&on_engine_tick);
    VirtualProtect(slot, 8, old, &old);
}
BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID) {
    if (r == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(h);
    // a normal exit, however early; a crash or a kill never gets here
    if (r == DLL_PROCESS_DETACH) host::starting(nullptr);
    return TRUE;
}
