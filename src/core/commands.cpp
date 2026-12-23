// What keelctl can ask the running game, the live self-test, and the pipe the questions come through.
#include "content.h"
#include "hooks.h"
#include "internal.h"
#include "keel/version.h"
#include "util.h"
#include <sddl.h>
#include <algorithm>
#include <condition_variable>
#include <filesystem>
#include <mutex>

namespace fs = std::filesystem;
using namespace ue;
namespace host {
// ---------------------------------------------------------------- commands
static std::vector<std::string> split(std::string_view s) {
    std::vector<std::string> r;
    std::string w;
    bool q = false, any = false;
    for (char c : s) {
        if (c == '"') {
            q = !q;
            any = true;
        } else if (c == ' ' && !q) {
            if (any || !w.empty()) r.push_back(w);
            w.clear();
            any = false;
        } else
            w += c;
    }
    if (any || !w.empty()) r.push_back(w);
    return r;
}
static UObject* target(const std::string& s) { // path, or a class name meaning its first live instance
    if (auto o = s.starts_with('/') || s.find('.') != s.npos ? find_object(s) : nullptr) return o;
    return (UObject*)api()->find_first(s.c_str()).ptr;
}
static std::string value(FProperty* p, void* container) {
    auto t = prop_type(p);
    auto v = (uint8_t*)container + p->offset;
    if (t == "BoolProperty") return v[p->b.byte_offset] & p->b.field_mask ? "True" : "False";
    if (t.find("Delegate") != t.npos) return "<delegate>";
    std::string s = text_get(p, v);
    return s.size() > 300 ? s.substr(0, 300) + "..." : s;
}
static std::string signature(UFunction* f) {
    std::string a, r = "void";
    for (auto p = f->props; is_param(p); p = (FProperty*)p->next) {
        if (p->pflags & CPF_Return)
            r = full_type(p);
        else
            a += (a.empty() ? "" : ", ") + std::string(p->pflags & CPF_Out ? "out " : "") + full_type(p) + " " +
                 str(p->name);
    }
    return str(f->name) + "(" + a + ") -> " + r + (f->fflags & FUNC_Native ? "  [native]" : "  [script]");
}
static std::string describe_class(UStruct* c, bool inherited) {
    std::string r;
    char b[64];
    static FName fid;
    if (!fid.id) find_name("Function", fid);
    for (; c; c = inherited ? c->super : nullptr) {
        snprintf(b, sizeof b, "  // size 0x%X", c->size);
        r += path(c) + (c->super ? " : " + str(c->super->name) : "") + b + "\n";
        for (auto p = c->props; p; p = (FProperty*)p->next) {
            snprintf(b, sizeof b, "  +0x%04X ", p->offset);
            r += b + full_type(p) + " " + str(p->name) +
                 (p->array_dim > 1 ? "[" + std::to_string(p->array_dim) + "]" : "") + "\n";
        }
        for (auto f = c->children; f; f = f->next)
            if (f->cls && f->cls->name == fid) r += "  " + signature((UFunction*)f) + "\n";
    }
    return r;
}
static UStruct* find_struct(const std::string& n) {
    FName id, cls;
    if (!find_name(n, id) || !find_name("ScriptStruct", cls)) return nullptr;
    UStruct* r = nullptr;
    each_object([&](UObject* o) {
        if (o->name == id && o->cls && is_a(o->cls, cls)) {
            r = (UStruct*)o;
            return false;
        }
        return true;
    });
    return r;
}
static std::string dump() {
    std::map<std::string, std::string> out;
    int n = 0;
    FName cls, st;
    find_name("Class", cls);
    find_name("ScriptStruct", st);
    each_object([&](UObject* o) {
        if (!o->cls) return true;
        if (!is_a(o->cls, cls) && !is_a(o->cls, st)) return true;
        const UObject* p = o;
        while (p->outer) p = p->outer;
        out[str(p->name)] += describe_class((UStruct*)o, false) + "\n";
        ++n;
        return true;
    });
    std::error_code ec;
    fs::path d = root + L"\\dump";
    fs::create_directories(d, ec);
    for (auto& [pk, txt] : out) {
        std::string f = pk;
        for (char& c : f)
            if (strchr("/\\:*?\"<>|", c)) c = '_';
        if (f.size() > 150) f.resize(150);
        util::write_file((d / (util::widen(f) + L".txt")).wstring(), txt);
    }
    return std::to_string(n) + " types in " + std::to_string(out.size()) + " files written to " +
           util::narrow(d.wstring()) + "\n";
}
static std::string selftest();
std::string run_command(std::string_view line) {
    auto a = split(util::trim(line));
    if (a.empty()) return "";
    const std::string c = a[0];
    auto need = [&](size_t n) { return a.size() > n; };
    static const char* changing[] = {"set", "call", "dump", "reload", "selftest"};
    bool own_command =
        std::any_of(subs.begin(), subs.end(), [&](auto& s) { return s->kind == Command && !s->dead && s->name == c; });
    if (!options.developer &&
        (own_command || std::any_of(std::begin(changing), std::end(changing), [&](auto w) { return c == w; })))
        return "error: '" + c +
               "' is for making mods. Set developer = true in keel\\keel.ini and start the game again.\n";
    if (c == "help") {
        std::string r =
            "status | mods | hooks | conflicts | perf | log [lines] | reload <mod|all> | enable <mod> | disable <mod> "
            "| content\nfind <Class> [max] | info <object> | get <object> <prop> | set <object> <prop> "
            "<value> | call <object> <Function> [param=value ...]\nclass <Class> [all] | dump | "
            "selftest\n(<object> is a full path, or a class name for its first live instance)\n";
        for (auto& s : subs)
            if (s->kind == Command && !s->dead) r += s->name + "  - " + s->help + " (" + s->mod->name + ")\n";
        return r;
    }
    if (c == "status")
        return "Keel " KEEL_VERSION ", API " + std::to_string(KEEL_API_VERSION) + (safe_mode ? ", SAFE MODE" : "") +
               (options.developer ? ", developer mode" : "") + "\ngame " + game_build() + "\nobjects " +
               std::to_string(g.objects->num) + "\nworld " +
               path(alive(cur_world) ? (UObject*)cur_world.ptr : nullptr) + "\nmods " +
               std::to_string(std::count_if(mods.begin(), mods.end(), [](auto& m) { return running(*m); })) +
               " running of " + std::to_string(mods.size()) + "\n";
    if (c == "mods") {
        std::string r;
        for (auto& m : mods) r += m->name + "  " + status(*m) + "\n";
        return r.empty() ? "no mods\n" : r;
    }
    if (c == "hooks") return hooks::describe();
    if (c == "conflicts") return hooks::conflicts() + content::conflicts();
    if (c == "perf") return describe_costs();
    if (c == "log") return util::log_tail(need(1) ? atoi(a[1].c_str()) : 40);
    if (c == "reload" && need(1)) {
        std::string r;
        for (auto& m : mods)
            if (m->has_code())
                if (a[1] == "all" || !_stricmp(m->name.c_str(), a[1].c_str())) {
                    if (disabled.count(m->name)) {
                        r += m->name + " is disabled\n";
                        continue;
                    }
                    r += m->name + (load(m.get()) ? " reloaded\n" : " failed: " + m->problem + "\n");
                }
        return r.empty() ? "no such mod\n" : r;
    }
    if ((c == "enable" || c == "disable") && need(1)) {
        auto m = find_mod(a[1]);
        if (!m) return "no such mod\n";
        auto e = set_enabled(*m, c == "enable");
        return e.empty() ? m->name + "  " + status(*m) + "\n" : "failed: " + e + "\n";
    }
    if (c == "content") return content::describe();
    if (c == "find" && need(1)) {
        int cap = need(2) ? atoi(a[2].c_str()) : 25;
        cap = std::clamp(cap, 1, 5000);
        std::vector<KeelObj> v(cap);
        int n = api()->find_all(a[1].c_str(), v.data(), cap);
        std::string r = std::to_string(n) + " found\n";
        for (int i = 0; i < n && i < cap; ++i) r += path((UObject*)v[i].ptr) + "\n";
        return r;
    }
    if (c == "class" && need(1)) {
        UStruct* k = find_class(a[1]);
        if (!k) k = find_struct(a[1]);
        if (!k) return "no such class or struct loaded\n";
        return describe_class(k, need(2) && a[2] == "all");
    }
    if (c == "info" && need(1)) {
        auto o = target(a[1]);
        if (!o) return "not found\n";
        std::string r = path(o) + "  (" + str(o->cls->name) + ")\n";
        for (UStruct* s = o->cls; s; s = s->super)
            for (auto p = s->props; p; p = (FProperty*)p->next) r += "  " + str(p->name) + " = " + value(p, o) + "\n";
        return r;
    }
    if ((c == "get" || c == "set") && need(2)) {
        auto o = target(a[1]);
        if (!o) return "not found\n";
        void* v;
        auto p = api()->prop(handle(o), a[2].c_str(), &v);
        if (!p) return "no such property\n";
        if (c == "set") {
            if (!need(3)) return "value missing\n";
            if (!api()->text_set(p, v, a[3].c_str())) return "the value was not accepted\n";
        }
        return value((FProperty*)p, o) + "\n";
    }
    if (c == "call" && need(2)) {
        auto o = target(a[1]);
        if (!o)
            if (auto k = find_class(a[1])) o = k->cdo;
        if (!o) return "not found\n";
        auto f = (FrameImpl*)api()->call_begin(handle(o), a[2].c_str());
        if (!f) return "no such function\n";
        std::string r;
        for (size_t i = 3; i < a.size() && r.empty(); ++i) {
            size_t e = a[i].find('=');
            void* v;
            auto p = e == std::string::npos ? nullptr
                                            : api()->call_param_named((KeelFrame*)f, a[i].substr(0, e).c_str(), &v);
            if (!p || !api()->text_set(p, v, a[i].substr(e + 1).c_str()))
                r = "bad argument '" + a[i] + "'; signature: " + signature(f->f) + "\n";
        }
        if (r.empty()) {
            api()->call_invoke((KeelFrame*)f);
            for (auto p = f->f->props; is_param(p); p = (FProperty*)p->next)
                if (p->pflags & CPF_Out) r += str(p->name) + " = " + value(p, f->mem) + "\n";
            if (r.empty()) r = "ok\n";
        }
        api()->call_end((KeelFrame*)f);
        return r;
    }
    if (c == "dump") return dump();
    if (c == "selftest") return selftest();
    for (size_t i = 0; i < subs.size(); ++i) {
        Sub* s = subs[i].get();
        if (s->kind != Command || s->dead || !s->mod->active || s->name != c) continue;
        std::string r;
        auto rest = std::string(util::trim(util::trim(line).substr(c.size())));
        bool ok = guard(s->mod, "command", [&] {
            ((KeelCommandFn)s->fn)(
                s->user, rest.c_str(),
                [](void* o, const char* t) {
                    *(std::string*)o += t;
                    *(std::string*)o += "\n";
                },
                &r);
        });
        return ok ? r : r + "the mod crashed; see the log\n";
    }
    return "unknown command or missing argument; try 'help'\n";
}

// ---------------------------------------------------------------- requests from the pipe
struct Request {
    std::string line, reply;
    bool started = false, dropped = false, done = false;
    std::mutex mu;
    std::condition_variable cv;
};
static std::mutex req_mu;
static std::vector<std::shared_ptr<Request>> requests;
void answer_requests() {
    std::vector<std::shared_ptr<Request>> all;
    {
        std::lock_guard l(req_mu);
        all.swap(requests);
    }
    for (auto& r : all) {
        {
            std::lock_guard l(r->mu);
            if (r->dropped) continue;
            r->started = true;
        }
        std::string out;
        if (!guard(nullptr, "command", [&] { out = run_command(r->line); }))
            out = "error: the command crashed; see the log\n";
        std::lock_guard l(r->mu);
        r->reply = std::move(out);
        r->done = true;
        r->cv.notify_all();
    }
}

// Live checks against the real engine, including the script interpreter's own argument decoding.
static std::string selftest() {
    std::string r;
    int bad = 0;
    auto check = [&](const char* n, bool ok) {
        r += (ok ? "pass  " : "FAIL  ") + std::string(n) + "\n";
        bad += !ok;
    };
    auto t = std::make_unique<KeelMod>();
    t->name = "selftest";
    t->active = true;
    auto m = t.get();
    auto A = api();
    auto math = A->class_default("KismetMathLibrary"), kstr = A->class_default("KismetStringLibrary");
    auto fn = find_function((UObject*)math.ptr, "Add_IntInt");
    auto s2n = find_function((UObject*)kstr.ptr, "Conv_StringToName");
    auto add = [&](int x, int y) {
        struct {
            int a, b, r;
        } p{x, y, 0};
        process_event((UObject*)math.ptr, fn, &p);
        return p.r;
    };
    // runs real bytecode: EX_CallMath <f> <args> EX_EndFunctionParms
    auto script = [&](UFunction* f, std::vector<uint8_t> args, void* out) {
        std::vector<uint8_t> b{0x68};
        b.insert(b.end(), (uint8_t*)&f, (uint8_t*)&f + 8);
        b.insert(b.end(), args.begin(), args.end());
        b.push_back(EX_EndParms);
        size_t n = b.size();
        b.push_back(EX_Return);
        b.push_back(EX_Nothing);
        alignas(16) uint8_t raw[sizeof(FFrame)]{};
        auto& s = *(FFrame*)raw;
        s.node = f;
        s.object = (UObject*)math.ptr;
        s.code = b.data() + 1;
        g.natives[0x68](s.object, s, out);
        return s.code == b.data() + n;
    };
    std::vector<uint8_t> two{0x1D, 40, 0, 0, 0, 0x1D, 2, 0, 0, 0},
        text{0x1F, 'K', 'e', 'e', 'l', 'T', 'e', 's', 't', 0};
    int v = 0;
    check("ProcessEvent call", add(40, 2) == 42);
    check("script call, unhooked", script(fn, two, &v) && v == 42);
    static int pre, post, seen;
    pre = post = seen = 0;
    KeelHookFn on_pre = [](void*, KeelCall* c) {
        void* a;
        ++pre;
        if (api()->hook_arg_named(c, "A", &a)) *(int*)a += 100;
    };
    KeelHookFn on_post = [](void*, KeelCall* c) {
        void* a;
        ++post;
        if (api()->hook_arg(c, -1, &a)) {
            seen = *(int*)a;
            *(int*)a += 1000;
        }
    };
    A->hook(m, "KismetMathLibrary.Add_IntInt", on_pre, on_post, nullptr, 0);
    check("native hook via ProcessEvent", add(40, 2) == 1142 && pre == 1 && post == 1 && seen == 142);
    v = 0;
    check("native hook via script bytecode", script(fn, two, &v) && v == 1142 && pre == 2 && post == 2);
    hooks::remove_owner(m);
    check("unhook restores the function", add(40, 2) == 42 && pre == 2);
    A->hook(
        m, "KismetMathLibrary.Add_IntInt", [](void*, KeelCall* c) { c->skip = 1; },
        [](void*, KeelCall* c) {
            void* a;
            if (api()->hook_arg(c, -1, &a)) *(int*)a = 7;
        },
        nullptr, 0);
    v = 0;
    check("skip the original and replace the result", add(1, 1) == 7 && script(fn, two, &v) && v == 7);
    hooks::remove_owner(m);
    static std::string got;
    A->hook(
        m, "KismetStringLibrary.Conv_StringToName",
        [](void*, KeelCall* c) {
            void* a;
            auto p = api()->hook_arg(c, 0, &a);
            char b[64];
            if (p && api()->text_get(p, a, b, 64) > 0) got = b;
            if (p && got == "KeelTest") api()->text_set(p, a, "KeelChanged");
        },
        nullptr, nullptr, 0);
    FName nm;
    check("string argument from script, rewritten by a hook",
        script(s2n, text, &nm) && got == "KeelTest" && str(nm) == "KeelChanged");
    hooks::remove_owner(m);
    {
        FProperty* p;
        auto a = reference_list(&p);
        auto held = [&] { return a && std::count(a->data, a->data + a->num, (UObject*)math.ptr) == 1; };
        bool on = A->keep(m, math) && A->keep(m, math) && held();
        A->release(m, math);
        check("keep and release an object", on && !held());
    }
    util::log("selftest", KEEL_LOG_INFO, "the next CRASHED line is deliberate");
    A->hook(m, "KismetMathLibrary.Add_IntInt", [](void*, KeelCall*) { *(volatile int*)8 = 1; }, nullptr, nullptr, 0);
    int x = add(40, 2);
    check("crash in a hook is contained", x == 42 && m->faulted && !m->active);
    hooks::remove_owner(m);
    KeelObj stale = math;
    stale.name ^= 1;
    check("stale handle is rejected", !A->alive(stale) && !A->call_begin(stale, "Add_IntInt") && A->alive(math));
    return r + (bad ? std::to_string(bad) + " FAILED\n" : "all passed\n");
}

// ---------------------------------------------------------------- command pipe: this Windows user only, local only
static void serve() {
    HANDLE tok;
    std::wstring sd = L"D:P(A;;GA;;;SY)";
    OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok);
    BYTE b[256];
    DWORD n = 0;
    LPWSTR sid = nullptr;
    if (!GetTokenInformation(tok, TokenUser, b, sizeof b, &n) ||
        !ConvertSidToStringSidW(((TOKEN_USER*)b)->User.Sid, &sid)) {
        log(KEEL_LOG_ERROR, "command pipe disabled: cannot read the user SID");
        return;
    }
    sd += L"(A;;GA;;;" + std::wstring(sid) + L")";
    SECURITY_ATTRIBUTES sa{sizeof sa};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sd.c_str(), SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr))
        return;
    std::wstring name = L"\\\\.\\pipe\\keel-" + std::to_wstring(GetCurrentProcessId());
    HANDLE p = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS, 1, 1 << 16, 1 << 16, 0, &sa);
    if (p == INVALID_HANDLE_VALUE) {
        log(KEEL_LOG_ERROR, "command pipe could not be created");
        return;
    }
    for (;;) {
        if (!ConnectNamedPipe(p, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED) {
            DisconnectNamedPipe(p);
            Sleep(100);
            continue;
        }
        // a silent client must not block the others
        std::string buf(65536, 0);
        DWORD got = 0, ready = 0;
        for (int i = 0; i < 200 && PeekNamedPipe(p, nullptr, 0, nullptr, &ready, nullptr) && !ready; ++i) Sleep(10);
        if (ready && ReadFile(p, buf.data(), (DWORD)buf.size(), &got, nullptr)) {
            auto r = std::make_shared<Request>();
            r->line = buf.substr(0, got);
            {
                std::lock_guard l(req_mu);
                requests.push_back(r);
            }
            std::string out;
            {
                std::unique_lock l(r->mu);
                out = r->cv.wait_for(l, std::chrono::seconds(20), [&] { return r->done; }) ? r->reply
                      : r->started ? "error: still working on it after 20 s; see the log\n"
                                   : "error: the game did not answer within 20 s, nothing was done\n";
                r->dropped = true;
            }
            out += '\0';
            for (size_t o = 0; o < out.size();) {
                DWORD w;
                if (!WriteFile(p, out.data() + o, (DWORD)std::min<size_t>(out.size() - o, 60000), &w, nullptr)) break;
                o += w;
            }
            FlushFileBuffers(p);
        }
        DisconnectNamedPipe(p);
    }
}
void start_pipe() {
    CloseHandle(CreateThread(
        nullptr, 0,
        [](void*) -> DWORD {
            serve();
            return 0;
        },
        nullptr, 0, nullptr));
}
} // namespace host
