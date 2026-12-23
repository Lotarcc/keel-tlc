// Crash protection: a mod's crash ends that mod, not the game, and what cannot be caught is blamed on the right mod next time.
#include "guard.h"
#include "hooks.h"
#include "internal.h"
#include "util.h"
#include <algorithm>

using namespace ue;
namespace host {
// ---------------------------------------------------------------- ledger: survives a crash because it is a mapped file
struct Ledger {
    char mod[64], what[64];
    uint32_t starting;
    char phase[16];
};
static Ledger* ledger;
static Ledger previous;
static Ledger fallback;
void open_ledger() {
    ledger = &fallback;
    HANDLE f = CreateFileW((root + L"\\state\\ledger.bin").c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ,
        nullptr, OPEN_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    if (HANDLE m = CreateFileMappingW(f, nullptr, PAGE_READWRITE, 0, sizeof(Ledger), nullptr))
        if (auto p = (Ledger*)MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, sizeof(Ledger))) ledger = p;
    previous = *ledger;
    previous.mod[63] = previous.what[63] = previous.phase[15] = 0;
    *ledger = {};
}
// With a mod to blame, only that mod is switched off. "keel" is Keel's own menu and content code.
bool previous_start_failed() { return !strcmp(previous.mod, "keel") || (previous.starting == 1 && !previous.mod[0]); }
const char* previous_mod() { return strcmp(previous.mod, "keel") ? previous.mod : ""; }
bool previous_own_fault() { return !strcmp(previous.mod, "keel"); }
const char* previous_what() { return previous.what; }
bool previous_failed_in(const char* phase) { return previous_start_failed() && !strcmp(previous.phase, phase); }
Blame::Blame(const std::string& mod) {
    memcpy(old, ledger->mod, 64);
    strncpy_s(ledger->mod, mod.c_str(), _TRUNCATE);
}
Blame::~Blame() { memcpy(ledger->mod, old, 64); }
void starting(const char* phase) {
    if (!ledger) return;
    strncpy_s(ledger->phase, phase ? phase : "", _TRUNCATE);
    ledger->starting = phase != nullptr;
}

// ---------------------------------------------------------------- crash guard
struct Fault {
    uint32_t code;
    std::string text;
};
static std::string where(const void* a) {
    HMODULE m = nullptr;
    char n[MAX_PATH] = "?";
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)a, &m)) {
        snprintf(n, sizeof n, "%p", a);
        return n;
    }
    GetModuleFileNameA(m, n, MAX_PATH);
    const char* b = strrchr(n, '\\');
    char r[MAX_PATH + 32];
    snprintf(r, sizeof r, "%s+0x%llx", b ? b + 1 : n, (unsigned long long)((uint8_t*)a - (uint8_t*)m));
    return r;
}
static void describe_fault(EXCEPTION_POINTERS* e, Fault& f) {
    auto r = e->ExceptionRecord;
    f.code = r->ExceptionCode;
    char b[128];
    if (f.code == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters > 1)
        snprintf(b, sizeof b, "access violation %s 0x%llx",
            r->ExceptionInformation[0] == 1   ? "writing"
            : r->ExceptionInformation[0] == 8 ? "executing"
                                              : "reading",
            (unsigned long long)r->ExceptionInformation[1]);
    else if (f.code == 0xE06D7363)
        snprintf(b, sizeof b, "uncaught C++ exception");
    else if (f.code == EXCEPTION_STACK_OVERFLOW) {
        f.text = "stack overflow";
        return;
    } else
        snprintf(b, sizeof b, "exception 0x%08X", f.code);
    f.text = std::string(b) + " at " + where(r->ExceptionAddress);
    CONTEXT c = *e->ContextRecord; // walk the crashed stack
    for (int i = 0; i < 12 && c.Rip; ++i) {
        DWORD64 base;
        auto fn = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
        if (i) f.text += "\n    " + where((void*)c.Rip);
        if (fn) {
            void* hd;
            DWORD64 fr;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, fn, &c, &hd, &fr, nullptr);
        } else {
            if (IsBadReadPtr((void*)c.Rsp, 8)) break;
            c.Rip = *(DWORD64*)c.Rsp;
            c.Rsp += 8;
        }
    }
}
static int filter(EXCEPTION_POINTERS* e, Fault* f) {
    switch (e->ExceptionRecord->ExceptionCode) {
    // debugger traffic
    case 0x40010006:
    case 0x4001000A:
    case 0x406D1388:
    case EXCEPTION_BREAKPOINT:
    case EXCEPTION_SINGLE_STEP: return EXCEPTION_CONTINUE_SEARCH;
    }
    __try {
        describe_fault(e, *f);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return EXCEPTION_EXECUTE_HANDLER;
}
static bool seh(void (*f)(void*), void* a, Fault* out) {
    __try {
        f(a);
        return true;
    } __except (filter(GetExceptionInformation(), out)) {
        if (out->code == EXCEPTION_STACK_OVERFLOW) _resetstkoflw();
        return false;
    }
}
// Everything Keel does for itself and for mods passes through guard(), so that is where time is measured. What a call spends in nested calls counts for those.
static KeelMod itself;
static double* nested;
static std::vector<float> frame_times;
static double clock_ms() {
    static const double k = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return 1000.0 / f.QuadPart;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart * k;
}
template <class F> static void every_cost(F f) {
    f(itself);
    for (auto& m : mods) f(*m);
}
void count_frame() {
    static double last;
    double t = clock_ms();
    if (last && frame_times.size() < 100000) frame_times.push_back((float)(t - last));
    last = t;
    every_cost([](KeelMod& m) {
        m.sum += m.spent;
        m.worst = (std::max)(m.worst, m.spent);
        m.spent = 0;
    });
}
std::string describe_costs() { // since the last time it was asked
    auto v = std::move(frame_times);
    frame_times.clear();
    if (v.empty()) return "no frames yet\n";
    double n = (double)v.size(), all = 0;
    for (float x : v) all += x;
    std::sort(v.begin(), v.end());
    char b[200];
    snprintf(b, sizeof b, "%d frames, %.2f ms each (%.0f fps), 1%% slower than %.2f ms\n", (int)n, all / n,
        1000 * n / all, v[(size_t)(n * 0.99)]);
    std::string r = b;
    every_cost([&](KeelMod& m) {
        if (m.sum > 0) {
            snprintf(b, sizeof b, "%-16s %.3f ms per frame, worst %.2f ms\n",
                &m == &itself ? "Keel itself" : m.name.c_str(), m.sum / n, m.worst);
            r += b;
        }
        m.sum = m.worst = 0;
    });
    return r;
}
bool guard(KeelMod* m, const char* what, void (*f)(void*), void* arg) {
    const bool timed = GetCurrentThreadId() == game_thread;
    double inside = 0, *outer = nested, t0 = 0;
    if (timed) nested = &inside, t0 = clock_ms();
    char pm[64], pw[64];
    memcpy(pm, ledger->mod, 64);
    memcpy(pw, ledger->what, 64);
    strncpy_s(ledger->what, what, _TRUNCATE);
    if (m) strncpy_s(ledger->mod, m->name.c_str(), _TRUNCATE);
    Fault x{};
    int depth = hooks::depth;
    bool ok = seh(f, arg, &x);
    if (timed) {
        double t = clock_ms() - t0;
        nested = outer;
        if (outer) *outer += t;
        (m ? *m : itself).spent += t - inside;
    }
    if (!ok && GetCurrentThreadId() == game_thread) hooks::depth = depth;
    memcpy(ledger->mod, pm, 64);
    memcpy(ledger->what, pw, 64);
    if (!ok) {
        util::log(m ? m->name : "keel", KEEL_LOG_ERROR, "CRASHED in " + std::string(what) + ": " + x.text);
        if (auto top = x.text.substr(0, x.text.find('\n')); top.find("Win64-Shipping.exe") != top.npos) {
            log(KEEL_LOG_WARN, "That was inside the game's own code, which may have left it half done: events and "
                               "drawing can stop working. Restart the game when you can.");
            notify("Keel",
                (m ? m->info.name : "Keel") +
                    " failed inside the game's own code. Restart the game soon, and keep an older save.",
                20);
        }
        if (m) {
            m->active = false;
            m->faulted = m->cleanup = true;
            m->problem = "crashed in " + std::string(what) + ": " + x.text.substr(0, x.text.find('\n'));
            log(KEEL_LOG_WARN,
                m->name + " was stopped. The game keeps running; rebuild or reload the mod to start it again.");
        }
    }
    return ok;
}
} // namespace host
