#include "hooks.h"
#include "host.h"
#include "util.h"
#include "MinHook.h"
#include <windows.h>
#include <malloc.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <set>
#include <unordered_map>

using namespace ue;
namespace hooks {
void (*invoke)(const Entry&, KeelHookFn, KeelCall*) = nullptr;

using List = std::vector<Entry>;
struct Hook { // never freed: another thread may still be inside the function when a hook is removed
    UFunction* fn = nullptr;
    KeelObj obj{};
    FuncSpec spec;
    bool native = false, no_args = false, stale = false;
    std::atomic<const List*> list{nullptr};
    ExecFn orig = nullptr;
    void* stub = nullptr; // native
    uint8_t op = 0;
    uint8_t* code = nullptr;
    UFunction* graph = nullptr; // script
    std::vector<uint8_t> tail;  // script that starts with EX_Return, kept runnable
    std::atomic<uint64_t> calls{0};
};
struct Reg {
    Entry e;
    FuncSpec spec;
    int flags;
    Hook* at = nullptr;
};
static std::vector<Reg> regs;
static std::vector<Hook*> all;

static constexpr uint8_t OP = 0xE7;
static const uint8_t ret_nothing[] = {EX_Return, EX_Nothing, 0, 0};
static ExecFn undefined_op;

// Function -> hook, readable from any thread without a lock. Written on the game thread only.
static constexpr size_t N = 8192;
static std::atomic<Hook*> table[N];
static size_t used;
static size_t slot(const void* p) { return (((uintptr_t)p >> 4) * 0x9E3779B97F4A7C15ull) >> 51; }
static Hook* lookup(const UFunction* f) {
    for (size_t i = slot(f), n = 0; n < N; i = (i + 1) % N, ++n) {
        Hook* h = table[i].load(std::memory_order_acquire);
        if (!h) return nullptr;
        if (h->fn == f) return h;
    }
    return nullptr;
}
static bool publish(Hook* h) {
    for (size_t i = slot(h->fn), n = 0; n < N; i = (i + 1) % N, ++n) {
        Hook* c = table[i].load();
        if (c && c->fn != h->fn) continue;
        if (!c && ++used > N * 3 / 4) {
            --used;
            return false;
        }
        table[i].store(h, std::memory_order_release);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- dispatch
// game thread only; a callback calling its own function does not re-enter itself
static std::vector<uint64_t> running;
int depth = 0;
struct Internal {
    FFrame* stack;
    void* result;
    Hook* hook;
    bool args;
};
static Internal& in(KeelCall* c) { return *(Internal*)c->internal[0]; }

static std::vector<uint64_t> removed; // while a hooked call was running
static void run(const List& l, KeelCall& c, bool post) {
    if (depth == 1 && !post) removed.clear();
    c.post = post;
    auto one = [&](const Entry& e) {
        KeelHookFn f = post ? e.post : e.pre;
        if (!f || std::find(running.begin(), running.end(), e.id) != running.end() ||
            std::find(removed.begin(), removed.end(), e.id) != removed.end())
            return;
        size_t depth = running.size();
        running.push_back(e.id);
        invoke(e, f, &c);
        running.resize(depth);
    };
    if (post)
        for (size_t i = l.size(); i-- > 0;) one(l[i]);
    else
        for (auto& e : l) one(e);
}
static bool wants(const List* l) { return l && !l->empty() && GetCurrentThreadId() == game_thread; }
static bool has_post(const List& l) {
    return std::any_of(l.begin(), l.end(), [](auto& e) { return e.post != nullptr; });
}
static KeelCall make_call(void* ctx, Hook* h, Internal& i) {
    KeelCall c{};
    c.self = handle((UObject*)ctx);
    c.function = h->fn;
    c.internal[0] = &i;
    return c;
}

static void __fastcall on_opcode(void* ctx, FFrame& s, void* result) {
    Hook* h = lookup(s.node);
    if (!h) {
        undefined_op(ctx, s, result);
        return;
    }
    auto original = [&](void* r) {
        if (h->op == EX_Return)
            s.code = h->tail.data();
        else
            g.natives[h->op](ctx, s, r);
    };
    const List* l = h->list.load(std::memory_order_acquire);
    if (!wants(l)) {
        original(result);
        return;
    }
    ++h->calls;
    ++depth;
    Internal i{&s, nullptr, h, true};
    KeelCall c = make_call(s.object, h, i);
    run(*l, c, false);
    if (c.skip)
        s.code = (uint8_t*)ret_nothing;
    else {
        original(result);
        // A post callback needs the body finished: run the same loop the interpreter would, leaving EX_Return to it.
        if (has_post(*l)) {
            alignas(16) uint8_t tmp[256];
            while (*s.code != EX_Return && !s.aborting) {
                int op = *s.code++;
                g.natives[op](s.object, s, tmp);
            }
        }
    }
    run(*l, c, true);
    --depth;
}

static void step(FFrame& s, void* out) {
    int op = *s.code++;
    g.natives[op](s.object, s, out);
}

extern "C" void __fastcall keel_on_native(void* ctx, FFrame& s, void* result, Hook* h) {
    const List* l = h->list.load(std::memory_order_acquire);
    if (!wants(l)) {
        h->orig(ctx, s, result);
        return;
    }
    ++h->calls;
    ++depth;
    bool direct = !s.code; // called through ProcessEvent: parameters are already in s.locals
    if (direct || h->no_args) {
        Internal i{&s, result, h, direct};
        KeelCall c = make_call(ctx, h, i);
        run(*l, c, false);
        if (!c.skip)
            h->orig(ctx, s, result);
        else if (!direct) { // nobody consumed the arguments: do it so the caller resumes at the right place
            auto tmp = (uint8_t*)_alloca(h->fn->parms_size + 32);
            tmp = (uint8_t*)(((uintptr_t)tmp + 15) & ~(uintptr_t)15);
            for (FProperty* p = h->fn->props; p && *s.code != EX_EndParms; p = (FProperty*)p->next) {
                if (!(p->pflags & CPF_Parm) || (p->pflags & CPF_Return)) continue;
                prop_init(p, tmp + p->offset);
                step(s, tmp + p->offset);
                prop_destroy(p, tmp + p->offset);
            }
            s.code++;
        }
        run(*l, c, true);
        --depth;
        return;
    }
    // Called from script: evaluate the arguments like the interpreter does, then call the original the way
    // ProcessEvent would. That gives callbacks real, editable parameters.
    UFunction* f = h->fn;
    size_t align = f->align > 16 ? f->align : 16;
    auto mem = (uint8_t*)_alloca(f->parms_size + align);
    mem = (uint8_t*)(((uintptr_t)mem + align - 1) & ~(align - 1));
    memset(mem, 0, f->parms_size);
    auto outs = (FOutParmRec*)_alloca(sizeof(FOutParmRec) * (f->nparms + 1));
    FOutParmRec* first = nullptr;
    FOutParmRec** last = &first;
    int nout = 0;
    auto link = [&](FProperty* p, uint8_t* a) {
        auto o = &outs[nout++];
        *o = {p, a, nullptr};
        *last = o;
        last = &o->next;
    };
    FProperty* p = f->props;
    for (; p && (p->pflags & CPF_Parm) && *s.code != EX_EndParms; p = (FProperty*)p->next) {
        if (p->pflags & CPF_Return) continue;
        uint8_t* v = mem + p->offset;
        prop_init(p, v);
        s.recent_addr = nullptr;
        s.recent_container = nullptr;
        step(s, v);
        if (p->pflags & CPF_Out) link(p, s.recent_addr ? s.recent_addr : v);
    }
    FProperty* done = p;
    s.code++; // EX_EndFunctionParms
    for (; p && (p->pflags & CPF_Parm); p = (FProperty*)p->next)
        if ((p->pflags & (CPF_Out | CPF_Return)) == CPF_Out) {
            prop_init(p, mem + p->offset);
            link(p, mem + p->offset);
        }
    for (p = f->props; p && (p->pflags & CPF_Parm); p = (FProperty*)p->next)
        if ((p->pflags & CPF_Return) && result) link(p, (uint8_t*)result);

    // not constructed, so not destroyed
    alignas(16) uint8_t raw[sizeof(FFrame)];
    memcpy(raw, &s, sizeof raw);
    FFrame& n = *(FFrame*)raw;
    n.node = f;
    n.object = (UObject*)ctx;
    n.code = nullptr;
    n.locals = mem;
    n.outs = first;
    n.chain = f->props;
    n.prev = &s;
    n.native = f;
    n.recent = nullptr;
    n.recent_addr = n.recent_container = nullptr;
    n.aborting = false;
    Internal i{&n, result, h, true};
    KeelCall c = make_call(ctx, h, i);
    run(*l, c, false);
    if (!c.skip) h->orig(ctx, n, result);
    run(*l, c, true);
    s.aborting |= n.aborting;
    --depth;
    bool evaluated = true;
    for (p = f->props; p && (p->pflags & CPF_Parm); p = (FProperty*)p->next) {
        if (p == done) evaluated = false;
        if (!(p->pflags & CPF_Return) && (evaluated || (p->pflags & CPF_Out))) prop_destroy(p, mem + p->offset);
    }
}

FProperty* arg(KeelCall* c, int index, std::string_view name, void** address) {
    *address = nullptr;
    auto& i = in(c);
    if (!i.args) return nullptr;
    FName id;
    if (!name.empty() && !find_name(name, id)) return nullptr;
    int k = 0;
    for (FProperty* p = i.hook->fn->props; p && (p->pflags & CPF_Parm); p = (FProperty*)p->next) {
        bool ret = p->pflags & CPF_Return;
        if (!(name.empty() ? (index == -1 ? ret : !ret && k++ == index) : p->name == id)) continue;
        if (p->pflags & CPF_Out)
            for (auto o = i.stack->outs; o; o = o->next)
                if (o->prop == p) {
                    *address = o->addr;
                    return p;
                }
        *address = ret && i.hook->native ? i.result : i.stack->locals + p->offset;
        return *address ? p : nullptr;
    }
    return nullptr;
}

// ---------------------------------------------------------------- executable stubs
static uint8_t* exec_alloc(size_t n) {
    static uint8_t *cur, *end;
    n = (n + 15) & ~(size_t)15;
    if (cur + n > end) {
        cur = (uint8_t*)VirtualAlloc(nullptr, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!cur) {
            end = nullptr;
            return nullptr;
        }
        end = cur + 0x10000;
    }
    uint8_t* r = cur;
    cur += n;
    return r;
}
static void* make_native_stub(Hook* h) { // mov r9, h ; mov rax, keel_on_native ; jmp rax
    uint8_t* c = exec_alloc(22);
    if (!c) return nullptr;
    void* t = (void*)&keel_on_native;
    c[0] = 0x49;
    c[1] = 0xB9;
    memcpy(c + 2, &h, 8);
    c[10] = 0x48;
    c[11] = 0xB8;
    memcpy(c + 12, &t, 8);
    c[20] = 0xFF;
    c[21] = 0xE0;
    FlushInstructionCache(GetCurrentProcess(), c, 22);
    return c;
}

// ---------------------------------------------------------------- install / remove
static bool installed(const Hook* h) {
    if (!alive(h->obj)) return false;
    return h->native ? h->fn->func == (ExecFn)h->stub : h->fn->script.data == h->code && h->code[0] == OP;
}
static bool custom_thunks(const UFunction* f) { // these read their arguments in their own way
    std::string c = str(f->outer->name);
    return c == "KismetArrayLibrary" || c == "BlueprintMapLibrary" || c == "BlueprintSetLibrary" ||
           c == "DataTableFunctionLibrary" || c == "StructUtilsFunctionLibrary" ||
           c == "BlueprintInstancedStructLibrary" ||
           c == "KismetSystemLibrary" && str(f->name).starts_with("Set") && str(f->name).ends_with("PropertyByName");
}
// An event nothing implements has no script, and the engine skips it. An empty body makes it run, so it can be hooked.
// The body stays (it does nothing) and lives in engine memory, because the engine frees it with the function.
static bool give_body(UFunction* f) {
    FuncSpec s;
    s.parse("KismetStringLibrary.Conv_StringToName");
    auto fn = find_function(s);
    auto p = fn ? find_prop(fn, "InString") : nullptr;
    if (!p) return false;
    wchar_t text[] = L"body";
    FString from{text, 5, 5}, to{};
    prop_copy(p, &to, &from);
    if (!to.data) return false;
    auto b = (uint8_t*)to.data;
    memset(b, 0, 10);
    b[0] = EX_Return;
    b[1] = EX_Nothing;
    f->script.max = 2;
    f->script.num = 2;
    f->script.data = b;
    return true;
}
static Hook* install(UFunction* f, const FuncSpec& spec, std::string& why) {
    if (Hook* h = lookup(f); h && !h->stale && installed(h)) return h;
    auto h = new Hook;
    h->fn = f;
    h->obj = handle(f);
    h->spec = spec;
    h->native = f->fflags & FUNC_Native;
    if (h->native) {
        if (((UClass*)f->outer)->cflags & 0x4000) {
            why = "native interface functions cannot be hooked; hook the implementing class";
            delete h;
            return nullptr;
        }
        h->orig = f->func;
        h->no_args = custom_thunks(f);
        h->stub = make_native_stub(h);
        if (!h->stub || !publish(h)) {
            why = "out of hook space";
            return nullptr;
        }
        InterlockedExchangePointer((void**)&f->func, h->stub);
    } else {
        if ((f->script.num < 1 || !f->script.data) && !give_body(f)) {
            why = "function has no script body";
            delete h;
            return nullptr;
        }
        h->code = f->script.data;
        h->op = h->code[0];
        h->graph = f->graph;
        if (h->op == OP) {
            why = "script is already patched by something else";
            delete h;
            return nullptr;
        }
        if (h->op == EX_Return) h->tail.assign(h->code, h->code + f->script.num);
        if (!publish(h)) {
            why = "out of hook space";
            delete h;
            return nullptr;
        }
        f->graph = nullptr; // ProcessEvent would otherwise jump past this function straight into the event graph
        InterlockedExchange8((char*)h->code, (char)OP);
    }
    all.push_back(h);
    return h;
}
static void uninstall(Hook* h) {
    if (installed(h)) {
        if (h->native)
            InterlockedExchangePointer((void**)&h->fn->func, (void*)h->orig);
        else {
            InterlockedExchange8((char*)h->code, (char)h->op);
            if (!h->fn->graph) h->fn->graph = h->graph;
        }
        h->stale = true;
        std::erase(all, h);
    } // else: gone, or someone patched on top of us; our stub keeps passing calls through
}
static void rebuild(Hook* h) {
    auto l = new List;
    for (auto& r : regs)
        if (r.at == h) l->push_back(r.e);
    std::stable_sort(l->begin(), l->end(), [](auto& a, auto& b) { return a.priority < b.priority; });
    // old list intentionally leaked (may be in use)
    h->list.store(l->empty() ? nullptr : l, std::memory_order_release);
    if (l->empty()) {
        delete l;
        uninstall(h);
    }
}
static bool bind(Reg& r, UFunction* f) {
    std::string why;
    Hook* h = install(f, r.spec, why);
    if (!h) {
        util::log("hooks", KEEL_LOG_ERROR, r.spec.text + ": " + why);
        return false;
    }
    if (r.flags & KEEL_HOOK_NO_ARGS) h->no_args = true;
    r.at = h;
    rebuild(h);
    util::log("hooks", KEEL_LOG_INFO, "bound " + path(f));
    return true;
}
bool init(std::string& why) {
    undefined_op = g.natives[0xFE];
    if (g.natives[OP] != undefined_op) {
        why = "opcode slot is in use";
        return false;
    }
    DWORD old;
    if (!VirtualProtect(&g.natives[OP], 8, PAGE_READWRITE, &old)) {
        why = "opcode table is read-only";
        return false;
    }
    g.natives[OP] = &on_opcode;
    running.reserve(64);
    return true;
}
void add(Entry e, const FuncSpec& s, int flags) {
    regs.push_back({e, s, flags});
    UFunction* f = find_function(s);
    if (!f)
        if (auto c = find_class(
                s.full ? std::string_view(s.text).substr(0, s.text.find_last_of(".:")) : std::string_view(s.cls))) {
            // The class is there, the function is not in it: it belongs to a parent, or it is misspelled.
            f = c->cdo ? find_function(c->cdo, s.func) : nullptr;
            auto who = ((KeelMod*)e.owner)->name;
            if (!f)
                util::log(who, KEEL_LOG_ERROR, "hook " + s.text + ": " + s.cls + " has no function called " + s.func);
            else {
                auto from = str(f->outer->name);
                util::log(who, KEEL_LOG_WARN,
                    "hook " + s.text + ": the function belongs to " + from + ", so calls on every " + from +
                        " arrive here; check self()");
                regs.back().spec.parse(from + "." + s.func); // binds again under its real name if the class is reloaded
            }
            if (!f) return;
        }
    if (f) {
        if (!bind(regs.back(), f)) std::erase_if(regs, [&](auto& r) { return r.e.id == e.id; });
    } else
        util::log("hooks", KEEL_LOG_INFO, s.text + " is not loaded yet; waiting for it");
}
template <class P> static bool remove_if(P pred) {
    if (depth) // the lists of the calls that are running still have it
        for (auto& r : regs)
            if (pred(r)) removed.push_back(r.e.id);
    std::vector<Hook*> touched;
    for (auto& r : regs)
        if (pred(r) && r.at && std::find(touched.begin(), touched.end(), r.at) == touched.end())
            touched.push_back(r.at);
    size_t n = std::erase_if(regs, pred);
    for (Hook* h : touched) rebuild(h);
    return n > 0;
}
bool remove(uint64_t id) {
    return remove_if([=](const Reg& r) { return r.e.id == id; });
}

void maintain(int budget) {
    static int32_t cursor;
    static unsigned tick;
    static UClass* fn_cls;
    if (++tick % 30 == 0)
        for (size_t i = 0; i < all.size();) { // unloaded with its level?
            Hook* h = all[i];
            if (installed(h) || (alive(h->obj) && h->native)) {
                ++i;
                continue;
            }
            util::log("hooks", KEEL_LOG_INFO, h->spec.text + " was unloaded; waiting for it");
            h->stale = true;
            h->list.store(nullptr);
            for (auto& r : regs)
                if (r.at == h) r.at = nullptr;
            all.erase(all.begin() + i);
        }
    if (std::none_of(regs.begin(), regs.end(), [](auto& r) { return !r.at; })) return;
    if (!fn_cls) fn_cls = find_class("Function");
    int32_t n = g.objects->num;
    for (; budget-- > 0; ++cursor) {
        if (cursor >= n) cursor = 0;
        auto& it = g.objects->chunks[cursor >> 16][cursor & 0xFFFF];
        if (((uint32_t)(it.flags_ref >> 32) & IF_Dead) || !it.obj || it.obj->cls != fn_cls ||
            (it.obj->flags & RF_NotReady))
            continue;
        auto f = (UFunction*)it.obj;
        for (size_t k = 0; k < regs.size(); ++k)
            if (!regs[k].at && regs[k].spec.match(f) && !bind(regs[k], f)) {
                regs.erase(regs.begin() + k);
                --k;
            }
    }
}
std::string conflicts() {
    std::map<Hook*, std::set<std::string>> who;
    for (auto& x : regs)
        if (x.at) who[x.at].insert(((KeelMod*)x.e.owner)->name);
    std::string r;
    for (auto& [h, names] : who)
        if (names.size() > 1) {
            r += h->spec.text + " is hooked by";
            for (auto& n : names) r += (n == *names.begin() ? " " : ", ") + n;
            r += "\n";
        }
    return r;
}
std::string describe() {
    std::string r;
    for (auto& x : regs)
        r += "#" + std::to_string(x.e.id) + " " + x.spec.text +
             (x.at ? (x.at->native ? "  native" : "  script") + std::string("  calls=") +
                         std::to_string(x.at->calls.load())
                   : "  waiting") +
             "\n";
    return r.empty() ? "no hooks\n" : r;
}

// ---------------------------------------------------------------- raw detours
struct Node {
    void* owner;
    void* to;
    std::atomic<void*> next;
    uint8_t* call_next;
};
struct Target {
    std::atomic<void*> head;
    void* trampoline;
    std::vector<Node*> nodes;
}; // newest last
static std::unordered_map<void*, Target*> targets;
static uint8_t* make_jump(std::atomic<void*>* cell) { // mov rax,[cell] ; jmp rax  (rax is free at a function entry)
    uint8_t* c = exec_alloc(12);
    if (!c) return nullptr;
    c[0] = 0x48;
    c[1] = 0xA1;
    memcpy(c + 2, &cell, 8);
    c[10] = 0xFF;
    c[11] = 0xE0;
    FlushInstructionCache(GetCurrentProcess(), c, 12);
    return c;
}
static void relink(Target* t) {
    void* n = t->trampoline;
    for (auto d : t->nodes) {
        d->next = n;
        n = d->to;
    }
    t->head = n;
}
bool detour(void* owner, void* target, void* to, void** original, std::string& why) {
    if (!target || !to || !original) {
        why = "null argument";
        return false;
    }
    static bool ready = MH_Initialize() == MH_OK;
    if (!ready) {
        why = "MinHook failed to start";
        return false;
    }
    Target*& t = targets[target];
    if (!t) {
        auto n = new Target{};
        auto j = make_jump(&n->head);
        auto s = j ? MH_CreateHook(target, j, &n->trampoline) : MH_ERROR_MEMORY_ALLOC;
        if (s != MH_OK) {
            why = MH_StatusToString(s);
            delete n;
            targets.erase(target);
            return false;
        }
        n->head = n->trampoline;
        t = n;
        if ((s = MH_EnableHook(target)) != MH_OK) {
            why = MH_StatusToString(s);
            return false;
        }
    }
    auto d = new Node{owner, to, t->head.load(), nullptr};
    d->call_next = make_jump(&d->next);
    if (!d->call_next) {
        delete d;
        why = "out of memory";
        return false;
    }
    *original = d->call_next;
    t->nodes.push_back(d);
    relink(t);
    return true;
}
bool has_detours(void* o) {
    for (auto& [a, t] : targets)
        for (auto n : t->nodes)
            if (n->owner == o) return true;
    return false;
}
void remove_owner(void* o) {
    remove_if([=](const Reg& r) { return r.e.owner == o; });
    // removed nodes keep their own next
    for (auto& [a, t] : targets)
        if (std::erase_if(t->nodes, [=](Node* n) { return n->owner == o; })) relink(t);
}
} // namespace hooks
