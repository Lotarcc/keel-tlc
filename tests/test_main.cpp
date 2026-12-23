// Offline tests. A small stand-in for the engine lives in this executable: names, objects, properties, ProcessEvent and
// a script interpreter that follow the real calling rules. Keel's own discovery has to find it first.
#include "content.h"
#include "saves.h"
#include "engine.h"
#include "hooks.h"
#include "host.h"
#include "util.h"
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#include <cstdio>
#include <filesystem>
#include <map>
#include <utility>
using namespace ue;
namespace fs = std::filesystem;
static int failed, ran;
void test_manager(void (*)(const char*, bool));
void test_cli(void (*)(const char*, bool));
void test_sdk(void (*)(const char*, bool));
void test_script(void (*)(const char*, bool));
static void check(const char* what, bool ok) {
    ++ran;
    failed += !ok;
    if (!ok) printf("FAIL  %s\n", what);
}

// ---------------------------------------------------------------- mock engine
static uint8_t* blocks[8192];
static ObjArray objects;
static ExecFn table[256];
static uint32_t name_at;
static int strings; // live string allocations
static FName name(const std::string& s) {
    static std::map<std::string, uint32_t> ids;
    auto i = ids.find(s);
    if (i != ids.end()) return {i->second, 0};
    uint8_t* e = blocks[0] + name_at * 2;
    *(uint16_t*)e = (uint16_t)(s.size() << 6);
    memcpy(e + 2, s.data(), s.size());
    uint32_t id = name_at;
    name_at += (uint32_t)(2 + s.size() + 1) / 2;
    ids[s] = id;
    return {id, 0};
}
static void* vt[128];
static UClass *c_class, *c_func, *c_object;
template <class T> T* mk(const char* n, UClass* cls, UObject* outer) {
    auto o = (T*)calloc(1, sizeof(T));
    o->vt = vt;
    o->cls = cls;
    o->name = name(n);
    o->outer = outer;
    o->index = objects.num;
    objects.chunks[0][objects.num++].obj = o;
    return o;
}
static void str_set(FString& d, const wchar_t* s, int n) {
    if (d.data) {
        free(d.data);
        --strings;
    }
    d = {};
    if (n) {
        d.data = (wchar_t*)malloc(n * 2);
        memcpy(d.data, s, n * 2);
        d.num = d.max = n;
        ++strings;
    }
}
static void* pv[64];
static FProperty* prop(UStruct* f, const char* type, const char* n, int size, uint64_t fl) {
    auto p = (FProperty*)calloc(1, sizeof(FProperty));
    auto c = (FFieldClass*)calloc(1, sizeof(FFieldClass));
    c->name = name(type);
    p->vt = pv;
    p->cls = c;
    p->name = name(n);
    p->array_dim = 1;
    p->elem_size = size;
    p->pflags = fl | (strcmp(type, "StrProperty") ? CPF_Pod | CPF_ZeroCtor | CPF_NoDtor : 0);
    p->offset = (f->size + (size >= 8 ? 7 : 3)) & ~(size >= 8 ? 7 : 3);
    f->size = p->offset + size;
    FProperty** t = &f->props;
    while (*t) t = (FProperty**)&(*t)->next;
    *t = p;
    return p;
}
static void step(FFrame& s, void* r) {
    int op = *s.code++;
    table[op](s.object, s, r);
}
static void copy_value(FProperty* p, void* d, const void* v) {
    if (d != v) prop_copy(p, d, v);
}
static void arg(FFrame& s, void* r) { // StepCompiledIn
    if (s.code) {
        step(s, r);
        return;
    }
    auto p = (FProperty*)s.chain;
    s.chain = p->next;
    if (p->pflags & CPF_Out) {
        auto o = s.outs;
        while (o->prop != p) o = o->next;
        s.recent_addr = o->addr;
        copy_value(p, r, o->addr);
    } else
        copy_value(p, r, s.locals + p->offset);
}
static void finish(FFrame& s) {
    if (s.code) s.code++;
}
static int fast_path;
static void mock_process_event(UObject* o, UFunction* f, void* params) {
    if (!(f->fflags & FUNC_Native) && !f->script.num) return; // an event nothing implements
    if (f->graph) {
        ++fast_path;
        f = f->graph;
    }
    alignas(16) uint8_t raw[sizeof(FFrame)]{};
    auto& s = *(FFrame*)raw;
    s.node = f;
    s.object = o;
    s.code = f->script.data;
    s.chain = f->props;
    FOutParmRec rec[8];
    int n = 0;
    FOutParmRec** last = &s.outs;
    bool nat = f->fflags & FUNC_Native;
    std::vector<uint8_t> loc(f->size + 16);
    if (!nat) memcpy(loc.data(), params, f->parms_size);
    s.locals = nat ? (uint8_t*)params : loc.data();
    for (auto p = f->props; p && (p->pflags & CPF_Parm); p = (FProperty*)p->next)
        if (p->pflags & CPF_Out) {
            rec[n] = {p, (uint8_t*)params + p->offset, nullptr};
            *last = &rec[n];
            last = &rec[n++].next;
        }
    f->func(o, s, f->ret_offset == 0xFFFF ? nullptr : (uint8_t*)params + f->ret_offset);
}
static void interpret(void* ctx, FFrame& s, void* r) {
    while (*s.code != EX_Return && !s.aborting) {
        alignas(16) uint8_t tmp[64];
        step(s, tmp);
    }
    s.code++;
    step(s, r);
}
#pragma pack(push, 1)
struct Thunk {
    uint8_t head[10], jmp[6];
    void* to;
    uint8_t tail[6];
};
#pragma pack(pop)
#pragma section(".text")
extern "C" __declspec(allocate(".text")) const Thunk pe_thunk = {
    {0xF7, 0x82, 0xB0, 0, 0, 0, 0, 4, 0, 0}, {0xFF, 0x25, 0, 0, 0, 0}, (void*)&mock_process_event, {}};
extern "C" __declspec(allocate(".text"))
const Thunk vm_thunk = {{0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90}, {0xFF, 0x25, 0, 0, 0, 0},
    (void*)&interpret, {0xFF, 0x90, 0x58, 2, 0, 0}};
static volatile int sink;
template <int N> static void filler(void*, FFrame&, void*) { sink = N; }
static void undefined(void*, FFrame&, void*) { sink = -1; }
template <class T> static T read(FFrame& s) {
    T v;
    memcpy(&v, s.code, sizeof v);
    s.code += sizeof v;
    return v;
}
static void op_local(void*, FFrame& s, void* r) {
    auto p = read<FProperty*>(s);
    s.recent = p;
    s.recent_addr = s.locals + p->offset;
    if (r) copy_value(p, r, s.recent_addr);
}
static void op_out(void*, FFrame& s, void* r) {
    auto p = read<FProperty*>(s);
    auto o = s.outs;
    while (o->prop != p) o = o->next;
    s.recent = p;
    s.recent_addr = o->addr;
    if (r) copy_value(p, r, o->addr);
}
static void op_let(void*, FFrame& s, void*) {
    read<FProperty*>(s);
    s.recent_addr = nullptr;
    step(s, nullptr);
    auto a = s.recent_addr;
    step(s, a);
}
static void op_int(void*, FFrame& s, void* r) { *(int*)r = read<int>(s); }
static void op_str(void*, FFrame& s, void* r) {
    std::string v = (char*)s.code;
    s.code += v.size() + 1;
    auto w = util::widen(v);
    str_set(*(FString*)r, w.c_str(), (int)w.size() + 1);
}
static void op_call(void* c, FFrame& s, void* r) {
    auto f = read<UFunction*>(s);
    f->func(c, s, r);
}
static void op_nothing(void*, FFrame&, void*) {}
template <int... I> static void fill(std::integer_sequence<int, I...>) { ((table[I] = &filler<I>), ...); }

static int add_calls;
static void exec_add(void*, FFrame& s, void* r) {
    int a = 0, b = 0;
    arg(s, &a);
    arg(s, &b);
    finish(s);
    ++add_calls;
    *(int*)r = a + b;
}
static void exec_s2n(void*, FFrame& s, void* r) {
    FString a{};
    arg(s, &a);
    finish(s);
    *(FName*)r = name(util::narrow({a.data, (size_t)a.num - 1}));
    str_set(a, nullptr, 0);
}
static void exec_bump(void*, FFrame& s, void*) {
    int a = 0, t = 0;
    arg(s, &a);
    s.recent_addr = nullptr;
    arg(s, &t);
    int& b = s.recent_addr ? *(int*)s.recent_addr : t;
    finish(s);
    b += a;
}

static UFunction* func(UClass* c, const char* n, ExecFn f, uint32_t fl) {
    auto x = mk<UFunction>(n, c_func, c);
    x->func = f;
    x->fflags = fl;
    x->ret_offset = 0xFFFF;
    x->next = c->children;
    c->children = x;
    return x;
}
static void seal(UFunction* f) {
    f->nparms = 0;
    for (auto p = f->props; p; p = (FProperty*)p->next)
        if (p->pflags & CPF_Parm) {
            ++f->nparms;
            f->parms_size = (uint16_t)(p->offset + p->elem_size);
            if (p->pflags & CPF_Return) f->ret_offset = (uint16_t)p->offset;
        }
}
struct Code {
    std::vector<uint8_t> b;
    Code& op(int o) {
        b.push_back((uint8_t)o);
        return *this;
    }
    template <class T> Code& v(T x) {
        b.insert(b.end(), (uint8_t*)&x, (uint8_t*)&x + sizeof x);
        return *this;
    }
};
static void script(UFunction* f, const Code& c) {
    f->script.data = (uint8_t*)malloc(c.b.size());
    memcpy(f->script.data, c.b.data(), c.b.size());
    f->script.num = f->script.max = (int)c.b.size();
}

static UClass *c_math, *c_bp;
static UObject *bp, *engine;
static UFunction *f_add, *f_bump, *f_twice, *f_empty;
static const uint64_t P = CPF_Parm, R = CPF_Parm | CPF_Out | CPF_Return;
static UFunction* make_twice() { // int Twice(int X) { return X + X; }
    auto f = func(c_bp, "Twice", (ExecFn)&vm_thunk, 0);
    auto x = prop(f, "IntProperty", "X", 4, P);
    auto r = prop(f, "IntProperty", "ReturnValue", 4, R);
    seal(f);
    script(f, Code()
                  .op(0x0F)
                  .v(r)
                  .op(0x48)
                  .v(r)
                  .op(0x68)
                  .v(f_add)
                  .op(0)
                  .v(x)
                  .op(0)
                  .v(x)
                  .op(EX_EndParms)
                  .op(EX_Return)
                  .op(0x48)
                  .v(r));
    return f;
}
static void build() {
    blocks[0] = (uint8_t*)calloc(1, 0x20000);
    name("None");
    name("ByteProperty");
    objects.chunks = (ObjItem**)calloc(2, 8);
    objects.chunks[0] = (ObjItem*)calloc(65536, sizeof(ObjItem));
    objects.max = 131072;
    objects.nchunks = 1;
    objects.maxchunks = 2;
    fill(std::make_integer_sequence<int, 0x74>{});
    for (int i = 0x74; i < 256; ++i) table[i] = undefined;
    table[EX_Return] = undefined;
    table[0] = op_local;
    table[0x48] = op_out;
    table[0x0F] = op_let;
    table[0x1D] = op_int;
    table[0x1F] = op_str;
    table[0x68] = op_call;
    table[EX_Nothing] = op_nothing;
    for (auto& v : vt) v = (void*)&undefined;
    vt[VT_ProcessEvent] = (void*)&pe_thunk;
    pv[PV_Init] = (void*)+[](FProperty* p, void* v) { memset(v, 0, p->elem_size); };
    pv[PV_Copy] = (void*)+[](FProperty* p, void* d, const void* s, int) {
        if (prop_type(p) != "StrProperty") return void(memcpy(d, s, p->elem_size));
        auto f = (const FString*)s;
        str_set(*(FString*)d, f->data, f->num);
    };
    pv[PV_Destroy] = (void*)+[](FProperty* p, void* v) {
        if (prop_type(p) == "StrProperty") str_set(*(FString*)v, nullptr, 0);
    };
    pv[PV_Export] = (void*)+[](FProperty* p, FString& o, const void* v, int, const void*, UObject*, int, UObject*) {
        if (prop_type(p) == "StrProperty") return str_set(o, ((FString*)v)->data, ((FString*)v)->num);
        auto w = std::to_wstring(*(const int*)v);
        str_set(o, w.c_str(), (int)w.size() + 1);
    };
    pv[PV_Import] = (void*)+[](FProperty* p, const wchar_t* t, void* v, int, UObject*, int, void*) -> const wchar_t* {
        if (prop_type(p) == "StrProperty") return str_set(*(FString*)v, t, (int)wcslen(t) + 1), t + wcslen(t);
        if (*t == L'(') {
            int n = 0;
            for (auto c = t; *c; ++c) n += *c == L',';
            auto& a = *(TArray<void*>*)v;
            free(a.data);
            a.data = (void**)calloc(++n, 8);
            a.num = a.max = n;
            return t + wcslen(t);
        }
        wchar_t* e;
        int x = (int)wcstol(t, &e, 10);
        if (e == t) return nullptr;
        *(int*)v = x;
        return e;
    };
    auto pkg = mk<UObject>("/Script/Mock", nullptr, nullptr);
    c_class = mk<UClass>("Class", nullptr, pkg);
    c_class->cls = c_class;
    c_func = mk<UClass>("Function", c_class, pkg);
    c_object = mk<UClass>("Object", c_class, pkg);
    pkg->cls = c_object;
    auto cls = [&](const char* n) {
        auto c = mk<UClass>(n, c_class, pkg);
        c->super = c_object;
        c->cdo = mk<UObject>((std::string("Default__") + n).c_str(), c, pkg);
        c->cdo->flags = RF_CDO;
        return c;
    };
    c_object->cdo = mk<UObject>("Default__Object", c_object, pkg);
    c_object->cdo->flags = RF_CDO;
    c_math = cls("KismetMathLibrary");
    auto kstr = cls("KismetStringLibrary");
    c_bp = cls("BP_Test_C");
    auto eng = cls("GameEngine");
    f_add = func(c_math, "Add_IntInt", exec_add, FUNC_Native);
    prop(f_add, "IntProperty", "A", 4, P);
    prop(f_add, "IntProperty", "B", 4, P);
    prop(f_add, "IntProperty", "ReturnValue", 4, R);
    seal(f_add);
    auto s2n = func(kstr, "Conv_StringToName", exec_s2n, FUNC_Native);
    prop(s2n, "StrProperty", "InString", 16, P);
    prop(s2n, "NameProperty", "ReturnValue", 8, R);
    seal(s2n);
    f_bump = func(c_math, "Bump", exec_bump, FUNC_Native);
    prop(f_bump, "IntProperty", "By", 4, P);
    prop(f_bump, "IntProperty", "Value", 4, P | CPF_Out);
    seal(f_bump);
    f_twice = make_twice();
    f_empty = func(c_bp, "Empty", (ExecFn)&vm_thunk, 0);
    seal(f_empty);
    script(f_empty, Code().op(EX_Return).op(EX_Nothing));
    f_empty->graph = f_empty;
    bp = mk<UObject>("BP_Test_C_0", c_bp, pkg);
    eng->size = 0x28;
    prop(eng, "ObjectProperty", "GameViewport", 8, 0);
    prop(eng, "IntProperty", "Health", 4, 0);
    auto flag = prop(eng, "BoolProperty", "Flag", 1, 0);
    flag->b = {1, 0, 4, 4};
    engine = (UObject*)calloc(1, 0x100);
    auto e = mk<UObject>("GameEngine_0", eng, pkg);
    memcpy(engine, e, sizeof *e);
    objects.chunks[0][e->index].obj = engine;
    auto gic = cls("GameInstance");
    gic->size = sizeof(UObject);
    prop(gic, "ArrayProperty", "ReferencedObjects", 16, 0);
    auto gi = (UObject*)calloc(1, 0x100);
    auto ge = mk<UObject>("GameInstance_0", gic, pkg);
    memcpy(gi, ge, sizeof *ge);
    objects.chunks[0][ge->index].obj = gi;
    while (objects.num < 1200) mk<UObject>("Filler", c_object, pkg);
}

// ---------------------------------------------------------------- tests
static int pre, post, last_result;
static KeelMod owner_a, owner_b;
static int twice(int x) {
    struct {
        int x, r;
    } p{x, 0};
    process_event(bp, bp->cls->children ? find_function(bp, "Twice") : nullptr, &p);
    return p.r;
}
static int add(int a, int b) {
    struct {
        int a, b, r;
    } p{a, b, 0};
    process_event(c_math->cdo, f_add, &p);
    return p.r;
}
static void cb_pre(void*, KeelCall* c) {
    ++pre;
    void* a;
    if (auto p = host::api()->hook_arg(c, 0, &a)) *(int*)a += 1;
}
static void cb_post(void*, KeelCall* c) {
    ++post;
    void* a;
    if (host::api()->hook_arg(c, -1, &a)) {
        last_result = *(int*)a;
        *(int*)a += 1000;
    }
}
static uint64_t next_test_id = 1u << 20;
static uint64_t hook(KeelMod& m, const char* n, KeelHookFn a, KeelHookFn b, int prio = 0) {
    FuncSpec s;
    s.parse(n);
    uint64_t id = next_test_id++;
    hooks::add({id, &m, a, b, nullptr, prio}, s, 0);
    return id;
}

static void test_util() {
    auto i = util::parse_ini("a=1\n[S]\r\nk = v = w \n# c\n; d\n x=\n");
    check("ini", i["a"] == "1" && i["S.k"] == "v = w" && i.count("S.x") && i.size() == 3);
    auto p = util::parse_pattern("48 8B ?? 05");
    check("pattern", p.size() == 4 && p[2] == -1 && p[3] == 5);
    check("bad pattern", util::parse_pattern("48 XZ").empty());
    std::string s = "h\xC3\xA9llo \xF0\x9F\x9A\x80";
    check("utf-8 round trip", util::narrow(util::widen(s)) == s);
}
static void test_script_hooks() {
    check("script baseline", twice(5) == 10);
    uint8_t first = f_twice->script.data[0];
    hook(owner_a, "BP_Test_C.Twice", cb_pre, cb_post);
    pre = post = 0;
    check("script pre/post", twice(5) == 1012 && pre == 1 && post == 1 && last_result == 12);
    check("other threads pass through", [] {
        int r = 0;
        HANDLE t = CreateThread(
            nullptr, 0,
            [](void* o) -> DWORD {
                *(int*)o = twice(5);
                return 0;
            },
            &r, 0, nullptr);
        WaitForSingleObject(t, INFINITE);
        CloseHandle(t);
        return r;
    }() == 10 && pre == 1);
    hooks::remove_owner(&owner_a);
    check("script unhook restores the byte", f_twice->script.data[0] == first && twice(5) == 10);
    hook(
        owner_a, "BP_Test_C.Twice", [](void*, KeelCall* c) { c->skip = 1; },
        [](void*, KeelCall* c) {
            void* a;
            host::api()->hook_arg(c, -1, &a);
            *(int*)a = 77;
        });
    add_calls = 0;
    check("script skip", twice(5) == 77 && add_calls == 0);
    hooks::remove_owner(&owner_a);
    pre = post = 0;
    fast_path = 0;
    hook(owner_a, "BP_Test_C.Empty", cb_pre, cb_post);
    int dummy[4]{};
    process_event(bp, f_empty, dummy);
    check("function that starts with return, event shortcut disabled", pre == 1 && post == 1 && fast_path == 0);
    hooks::remove_owner(&owner_a);
    check("event shortcut restored", f_empty->graph == f_empty && f_empty->script.data[0] == EX_Return);
    {
        auto ev = func(c_bp, "Unimplemented", (ExecFn)&vm_thunk, 0);
        seal(ev);
        pre = post = 0;
        int d[4]{};
        hook(owner_a, "BP_Test_C.Unimplemented", cb_pre, cb_post);
        process_event(bp, ev, d);
        bool on = pre == 1 && post == 1;
        hooks::remove_owner(&owner_a);
        process_event(bp, ev, d);
        check("event without a body", on && pre == 1 && ev->script.data[0] == EX_Return);
        str_set(*(FString*)&ev->script, nullptr, 0);
    } // the engine frees a function's script with the function
    static std::string order;
    order.clear();
    hook(owner_a, "BP_Test_C.Twice", [](void*, KeelCall*) { order += "a"; }, [](void*, KeelCall*) { order += "A"; }, 2);
    hook(owner_b, "BP_Test_C.Twice", [](void*, KeelCall*) { order += "b"; }, [](void*, KeelCall*) { order += "B"; }, 1);
    twice(1);
    check("priority order, post reversed", order == "baAB");
    hooks::remove_owner(&owner_a);
    order.clear();
    twice(1);
    check("removing one owner keeps the other", order == "bB");
    hooks::remove_owner(&owner_b);
    static int nested;
    nested = 0;
    hook(
        owner_a, "BP_Test_C.Twice",
        [](void*, KeelCall*) {
            if (++nested < 5) check("hook may call its own function", twice(3) == 6);
        },
        nullptr);
    check("nested call", twice(4) == 8 && nested == 1);
    hooks::remove_owner(&owner_a);
}
static void test_native_hooks() {
    pre = post = 0;
    hook(owner_a, "KismetMathLibrary.Bump", cb_pre, nullptr);
    struct {
        int by, v;
    } p{2, 10};
    process_event(c_math->cdo, f_bump, &p);
    check("native out param via ProcessEvent", p.v == 13 && pre == 1);
    // local int V = 20; Bump(5, V)
    auto f = func(c_bp, "Caller", (ExecFn)&vm_thunk, 0);
    auto r = prop(f, "IntProperty", "ReturnValue", 4, R);
    auto v = prop(f, "IntProperty", "V", 4, 0);
    seal(f);
    script(f, Code()
                  .op(0x0F)
                  .v(v)
                  .op(0)
                  .v(v)
                  .op(0x1D)
                  .v(20)
                  .op(0x68)
                  .v(f_bump)
                  .op(0x1D)
                  .v(5)
                  .op(0)
                  .v(v)
                  .op(EX_EndParms)
                  .op(0x0F)
                  .v(r)
                  .op(0x48)
                  .v(r)
                  .op(0)
                  .v(v)
                  .op(EX_Return)
                  .op(0x48)
                  .v(r));
    int out = 0;
    process_event(bp, f, &out);
    check("native out param via script writes the caller's variable", out == 26 && pre == 2);
    hooks::remove_owner(&owner_a);
    out = 0;
    process_event(bp, f, &out);
    check("same call unhooked", out == 25);
    hook(owner_a, "KismetMathLibrary.Add_IntInt", nullptr, cb_post);
    check("script calling a hooked native", twice(5) == 1010);
    hooks::remove_owner(&owner_a);
    c_bp->cflags = 0x4000;
    auto n = func(c_bp, "IfaceNative", exec_add, FUNC_Native);
    hook(owner_a, "BP_Test_C.IfaceNative", cb_pre, nullptr);
    check("interface natives are refused", n->func == exec_add);
    c_bp->cflags = 0;
}
static void test_late_binding() {
    hook(owner_a, "BP_Test_C.Later", cb_pre, nullptr);
    pre = 0;
    check("waits for an unloaded function", hooks::describe().find("waiting") != std::string::npos);
    auto f = func(c_bp, "Later", (ExecFn)&vm_thunk, 0);
    seal(f);
    script(f, Code().op(EX_Nothing).op(EX_Return).op(EX_Nothing));
    int d[4]{};
    for (int i = 0; i < 4; ++i) hooks::maintain(2048);
    process_event(bp, f, d);
    check("binds when it appears", pre == 1);
    objects.chunks[0][f->index].flags_ref |= (int64_t)IF_Dead << 32;
    c_bp->children = c_bp->children->next;
    for (int i = 0; i < 40; ++i) hooks::maintain(2048);
    auto g2 = func(c_bp, "Later", (ExecFn)&vm_thunk, 0);
    seal(g2);
    script(g2, Code().op(EX_Nothing).op(EX_Return).op(EX_Nothing));
    for (int i = 0; i < 40; ++i) hooks::maintain(2048);
    process_event(bp, g2, d);
    check("rebinds after a reload of the class", pre == 2);
    hooks::remove_owner(&owner_a);
}
__declspec(noinline) static int target(int x) {
    sink = x;
    return x * 3 + sink;
}
static int (*next_a)(int), (*next_b)(int);
static void test_detours() {
    std::string why;
    auto volatile call = &target;
    auto A = [](int x) { return next_a(x) + 100; };
    auto B = [](int x) { return next_b(x) * 2; };
    check("detour", hooks::detour(&owner_a, (void*)&target, (void*)+A, (void**)&next_a, why) && call(1) == 104);
    check(
        "chained detours", hooks::detour(&owner_b, (void*)&target, (void*)+B, (void**)&next_b, why) && call(1) == 208);
    hooks::remove_owner(&owner_a);
    check("remove the first detour", call(1) == 8);
    hooks::remove_owner(&owner_b);
    check("remove all detours", call(1) == 4 && !hooks::has_detours(&owner_a));
}
static bool has(const std::string& s, const char* t) { return s.find(t) != std::string::npos; }
static std::string cmd(const char* c) { return host::run_command(c); }
static void test_commands() {
    std::string r = cmd("selftest");
    check("built-in selftest", has(r, "all passed"));
    if (!has(r, "all passed")) printf("%s", r.c_str());
    check("set/get int", cmd("set GameEngine Health 55") == "55\n" && cmd("get GameEngine Health") == "55\n");
    check("bad value refused", has(cmd("set GameEngine Health abc"), "not accepted"));
    check("bitfield bool", cmd("set GameEngine Flag true") == "True\n" &&
                               ((uint8_t*)engine)[find_prop(engine->cls, "Flag")->offset] == 4 &&
                               cmd("set GameEngine Flag 0") == "False\n");
    check("call by class name", cmd("call KismetMathLibrary Add_IntInt A=2 B=3") == "ReturnValue = 5\n");
    check("bad argument", has(cmd("call KismetMathLibrary Add_IntInt Z=2"), "signature"));
    check("find and path", has(cmd("find BP_Test_C"), "/Script/Mock.BP_Test_C_0"));
    check("class",
        has(cmd("class KismetMathLibrary"), "Add_IntInt(IntProperty A, IntProperty B) -> IntProperty  [native]"));
    check("unknown", has(cmd("nope"), "unknown command"));
}
static void test_mods(const fs::path& dir, const wchar_t* crash_dll) {
    auto wait = [](auto ok) {
        for (int i = 0; i < 40; ++i) {
            host::tick(0.016f);
            if (ok()) return true;
            Sleep(100);
        }
        return false;
    };
    check("mod blamed for the last crash is disabled",
        has(cmd("mods"), "CrashTest  off  (the game died while running it (tick))"));
    check("enable", cmd("enable CrashTest") == "CrashTest  running\n");
    cmd("typo");
    check("C++ error is logged, mod keeps running",
        has(cmd("log 3"), "no property 'NoSuchThing'") && has(cmd("mods"), "CrashTest  running"));
    cmd("wrong_type");
    check("type mismatch is caught", has(cmd("log 3"), "does not match the C++ type"));
    cmd("crash_command");
    check("crash stops only the mod",
        has(cmd("mods"), "CrashTest  stopped  (crashed in command: access violation writing 0x0"));
    fs::last_write_time(dir / "keel/mods/CrashTest/CrashTest.dll", fs::file_time_type::clock::now());
    check("a new build restarts it", wait([] { return has(cmd("mods"), "CrashTest  running"); }));
    cmd("crash_tick");
    host::tick(0.016f);
    check("crash in tick stops only the mod", has(cmd("mods"), "crashed in tick"));
    host::tick(0.016f);
    check("manual reload", has(cmd("reload CrashTest"), "reloaded"));
    util::write_file(dir / "keel/mods/CrashTest/CrashTest.dll", "junk");
    check("broken build leaves the old version running",
        wait([] { return has(cmd("mods"), "not a 64-bit Windows DLL"); }) && has(cmd("mods"), "CrashTest  running"));
    fs::copy_file(crash_dll, dir / "keel/mods/CrashTest/CrashTest.dll", fs::copy_options::overwrite_existing);
    for (int i = 0; i < 12; ++i) cmd("typo");
    host::tick(0.016f);
    check("a mod that keeps failing is suspended", has(cmd("mods"), "suspended after 10 errors"));
    check("disable", cmd("disable CrashTest") == "CrashTest  off\n");
}
static void test_content(const fs::path& dir) {
    std::vector<std::string> bad;
    auto s = content::parse("\xEF\xBB\xBF# note\r\n[item DA_A]\r\nbased_on = DA_B\r\nComponents = ((@DA_C, 2),\r\n   "
                            "(@DA_D, 1))\r\nName = a = b\r\n\r\n[edit DA_E]\nItems += @DA_A\nWeight=2",
        bad);
    check("content sections", bad.empty() && s.size() == 2 && s[0].kind == "item" && s[0].name == "DA_A" &&
                                  s[1].line == 8 && s[0].entries.size() == 3);
    check("content values", s[0].entries[1].value == "((@DA_C, 2), (@DA_D, 1))" && s[0].entries[2].value == "a = b" &&
                                s[1].entries[0].add && s[1].entries[0].key == "Items" && !s[1].entries[1].add);
    s = content::parse("x = 1\n[thing A]\na = 1\n[item]\n[item B\n[item C]\nnonsense\n= 3", bad);
    check("content mistakes are reported", bad.size() == 6 && has(bad[0], "line 1: a value outside") &&
                                               has(bad[1], "unknown section [thing]") && s.size() == 1 &&
                                               s[0].name == "C");
    auto r = [](const std::string& n) { return "/P." + n; };
    check("content references",
        content::expand("((@DA_A,2),(@\"my file.png\",1)) a@@b", r) == "((\"/P.DA_A\",2),(\"/P.my file.png\",1)) a@b");
    int threw = 0;
    for (auto t : {"@", "@ x", "@\"open"}) try {
            content::expand(t, r);
        } catch (const std::exception&) { ++threw; }
    check("bad references are refused", threw == 3);
    // paks: links appear for wanted mods only, and clearing them never touches the mod's files
    auto root = dir / "G/Binaries/Win64/keel", paks = dir / "G/Content/Paks";
    fs::create_directories(root / "mods/One/paks");
    fs::create_directories(root / "mods/Two");
    fs::create_directories(paks);
    util::write_file(root / "mods/One/paks/a.pak", "data");
    util::write_file(paks / "game.pak", "game");
    content::link_paks(root.wstring(), {L"One", L"Two"});
    check("pak folder linked", util::read_file(paks / "~keel/One/a.pak") == "data" && !fs::exists(paks / "~keel/Two"));
    check("a pak without its utoc is reported", content::problem("One").find("a.pak needs") == 0);
    content::link_paks(root.wstring(), {});
    check("pak links removed, files kept", !fs::exists(paks / "~keel") &&
                                               util::read_file(root / "mods/One/paks/a.pak") == "data" &&
                                               util::read_file(paks / "game.pak") == "game");
    // save backups
    auto sv = dir / "Saved/SaveGames", bk = dir / "bk";
    fs::create_directories(sv / "1");
    auto put = [&](const char* t, int age) {
        util::write_file(sv / "1/a.sav", t);
        fs::last_write_time(sv / "1/a.sav", fs::file_time_type::clock::now() - std::chrono::hours(age));
    };
    auto name = [](int n) {
        char s[32];
        snprintf(s, sizeof s, "2026-01-01_00-00-%02d", n);
        return std::string(s);
    };
    const std::string apart = "_before-mods-changed";
    auto run = [&](std::set<std::string> on, int n) { // a start of the game; the name if there is something new
        auto c = saves::backup(sv.wstring(), bk.wstring(), on, name(n));
        saves::set_mods(bk.wstring(), on);
        return c.fresh ? c.name : "";
    };
    auto count = [&] {
        int k = 0;
        for (auto& d : fs::directory_iterator(bk)) k += d.is_directory();
        return k;
    };
    check("save profile from the command line",
        saves::profile(L"g.exe") == L"Saved" &&
            saves::profile(L"\"C:\\a b\\g.exe\" \"-saveddirsuffix=T1\"") == L"Saved_T1" &&
            saves::profile(L"g.exe -x -SavedDirSuffix=T1 -y") == L"Saved_T1" &&
            saves::profile(L"g.exe -saveddirsuffix=\"T1\" -y") == L"Saved_T1" &&
            saves::profile(L"g.exe -saveddirsuffix=..\\x") == L"Saved");
    check("nothing to back up", saves::backup(sv.wstring(), bk.wstring(), {"A"}, name(0)).name.empty());
    for (auto n : {"2026-01-01_00-00-00 before the boss", "2025-01-01_00-00-00_by-hand", "My save"})
        fs::create_directories(bk / n);
    for (int i = 1; i <= 8; ++i) {
        put(("s" + std::to_string(i)).c_str(), 20 - i);
        run({"A", "B"}, i);
    }
    check("the last 5 copies are kept, and all that the player named",
        count() == 8 && fs::exists(bk / name(8)) && !fs::exists(bk / name(3)) &&
            fs::exists(bk / "2026-01-01_00-00-00 before the boss"));
    check("no second copy of the same save", run({"A", "B"}, 9).empty() && count() == 8);
    check("the save from before a mod went is set apart", run({"A"}, 10) == name(8) + apart);
    for (int i = 11; i <= 20; ++i) {
        put(("t" + std::to_string(i)).c_str(), 40 - i);
        run({"A"}, i);
    }
    check("and outlives later copies", count() == 9 && util::read_file(bk / (name(8) + apart) / "1/a.sav") == "s8");
    put("an older save put back", 900);
    check("an older save is copied and stays",
        run({"A"}, 21) == name(21) && util::read_file(bk / name(21) / "1/a.sav") == "an older save put back" &&
            count() == 9);
    // Keel gives up on a new version of the game: the copy of that start is from before, those of later starts are not
    put("with mods", 5);
    auto c = saves::backup(sv.wstring(), bk.wstring(), {"A"}, name(22));
    check("copy at a start that fails", c.fresh && saves::had_mods(bk.wstring()));
    saves::set_apart(bk.wstring(), util::widen(c.name)), saves::set_mods(bk.wstring(), {});
    put("without mods", 4);
    c = saves::backup(sv.wstring(), bk.wstring(), {"A"}, name(23));
    check("is set apart, and only that one",
        fs::exists(bk / (name(22) + apart)) && c.name == name(23) && !saves::had_mods(bk.wstring()));
    fs::create_directories(dir / "keel/mods/Pack/content");
    util::write_file(dir / "keel/mods/Pack/mod.ini", "[mod]\nname = My pack\nversion = 1.2\n");
    util::write_file(dir / "keel/mods/Pack/content/x.ini", "[item DA_X]\nbased_on = DA_Y\n");
    for (int i = 0; i < 30 && !has(cmd("mods"), "Pack"); ++i) {
        host::tick(0.016f);
        Sleep(50);
    }
    if (!has(cmd("mods"), "Pack  running"))
        printf("%s%s%s", cmd("mods").c_str(), cmd("content").c_str(), cmd("log 12").c_str());
    check("a mod without a DLL", has(cmd("mods"), "Pack  running") && has(cmd("content"), "Pack  item DA_X  waiting"));
    check("switching content off needs a restart",
        has(cmd("disable Pack"), "off, restart the game") && has(cmd("enable Pack"), "Pack  running\n"));
    for (auto& m : host::all_mods())
        if (m->name == "Pack") check("mod description", m->info.name == "My pack" && m->info.version == "1.2");
}
// Mods that need each other, settings of the player over those of the mod, and folders that come and go while playing.
static void test_manager_live(const fs::path& dir) {
    auto mods = dir / "keel/mods";
    auto add = [&](const char* id, const std::string& ini) {
        fs::create_directories(mods / id / "content");
        util::write_file((mods / id / "mod.ini").wstring(), "[mod]\n" + ini);
    };
    auto wait = [](auto ok) {
        for (int i = 0; i < 60; ++i) {
            host::tick(0.016f);
            if (ok()) return true;
            Sleep(50);
        }
        return false;
    };
    auto mod = [](const char* id) -> KeelMod* {
        for (auto& m : host::all_mods())
            if (m->name == id) return m.get();
        return nullptr;
    };
    add("Upper", "requires = Lower >= 1.0\n");
    check("a mod waits for what it needs",
        wait([&] { return has(cmd("mods"), "Upper  stopped  (needs Lower >= 1.0.0, which is not installed)"); }));
    add("Lower", "version = 1.1\n");
    check("and starts when it arrives",
        wait([&] { return has(cmd("mods"), "Upper  running") && has(cmd("mods"), "Lower  running"); }));
    check(
        "load order", mod("Lower") && [&] {
            size_t a = 0, b = 0, i = 0;
            for (auto& m : host::all_mods()) {
                if (m->name == "Lower") a = i;
                if (m->name == "Upper") b = i;
                ++i;
            }
            return a < b;
        }());
    cmd("disable Lower");
    check("switching off what others need", has(cmd("mods"), "needs Lower, which is off"));
    cmd("disable Upper");
    check("switching on brings along what is needed",
        has(cmd("enable Upper"), "Upper  running") && has(cmd("mods"), "Lower  running"));

    auto lower = mod("Lower");
    util::write_file((mods / "Lower/settings.ini").wstring(),
        "[speed.travel]\ntype = number\ndefault = 600\nmin = 100\nmax = "
        "2000\nstep = 50\n[view]\ntype = choice\nchoices = cab, outside\n");
    util::write_file((mods / "Lower/config.ini").wstring(), "[speed]\ntravel = 700\n[keys]\nuse = E\n");
    check("settings appear", wait([&] { return lower->settings.size() == 1; }) && lower->cfg["speed.travel"] == "700" &&
                                 lower->cfg["keys.use"] == "E");
    check("a setting of the player",
        host::set_setting(*lower, "speed.travel", "815").empty() && lower->cfg["speed.travel"] == "800" &&
            util::parse_ini(util::read_file((dir / "keel/config/Lower.ini").wstring()))["speed.travel"] == "800");
    check("one that does not fit",
        has(host::set_setting(*lower, "speed.travel", "fast"), "does not fit") && lower->cfg["speed.travel"] == "800");
    check("back to the default leaves nothing behind",
        host::set_setting(*lower, "speed.travel", "700").empty() &&
            util::read_file((dir / "keel/config/Lower.ini").wstring()).empty());
    util::write_file((dir / "keel/config/Lower.ini").wstring(), "[speed]\ntravel = 1200\n[keys]\nuse = F\n");
    check("changed from outside",
        wait([&] { return lower->cfg["speed.travel"] == "1200" && lower->cfg["keys.use"] == "F"; }));

    add("Lower", "version = 1.2\n");
    check("mod.ini changed while playing", wait([&] { return lower->info.version == "1.2"; }));
    auto status = util::parse_ini(util::read_file((dir / "keel/state/status.ini").wstring()));
    check("status for the tools", status["keel.phase"] == "running" && status["mod.Lower.state"] == "running" &&
                                      status["mod.Lower.version"] == "1.2");
    std::error_code ec;
    fs::remove_all(mods / "Lower", ec);
    check("a folder that goes away", wait([&] { return !mod("Lower") && has(cmd("mods"), "Upper  stopped"); }));
}
void test_model(void (*)(const char*, bool));
// A crash of the tests themselves says where it happened.
static LONG WINAPI crashed(EXCEPTION_POINTERS* e) {
    auto p = GetCurrentProcess();
    SymInitialize(p, nullptr, TRUE);
    void* at[24];
    printf("CRASHED %08lX\n", e->ExceptionRecord->ExceptionCode);
    at[0] = e->ExceptionRecord->ExceptionAddress;
    int n = 1 + CaptureStackBackTrace(0, 23, at + 1, nullptr);
    for (int i = 0; i < n; ++i) {
        alignas(SYMBOL_INFO) char b[sizeof(SYMBOL_INFO) + 256]{};
        auto s = (SYMBOL_INFO*)b;
        s->SizeOfStruct = sizeof *s, s->MaxNameLen = 255;
        IMAGEHLP_LINE64 l{sizeof l};
        DWORD d;
        SymFromAddr(p, (DWORD64)at[i], nullptr, s);
        SymGetLineFromAddr64(p, (DWORD64)at[i], &d, &l);
        printf("  %s:%lu\n", s->Name, l.LineNumber);
    }
    fflush(stdout);
    return EXCEPTION_EXECUTE_HANDLER;
}
int wmain(int c, wchar_t** v) {
    SetUnhandledExceptionFilter(crashed);
    owner_a.name = "a";
    owner_b.name = "b";
    owner_a.active = owner_b.active = true;
    build();
    util::log_open(L"");
    std::string why;
    auto mod = (uint8_t*)GetModuleHandleW(nullptr);
    test_util();
    test_model(check);
    bool ok = discover(mod, why) && verify(why);
    check("discovery and layout checks", ok);
    if (!ok) {
        printf("%s\n", why.c_str());
        return 1;
    }
    check("finds the engine", game_engine() == engine);
    game_thread = GetCurrentThreadId();
    check("startup self test", self_test(why) && hooks::init(why));
    auto dir = fs::temp_directory_path() / ("keel-test-" + std::to_string(GetCurrentProcessId()));
    {
        std::error_code ec;
        fs::remove_all(dir, ec);
    } /* process numbers come back */
    host::root = (dir / "keel").wstring();
    fs::create_directories(dir / "keel/state");
    fs::create_directories(dir / "keel/mods/CrashTest");
    if (c > 1) fs::copy_file(v[1], dir / "keel/mods/CrashTest/CrashTest.dll");
    std::string led(148, 0);
    led.replace(0, 9, "CrashTest");
    led.replace(64, 4, "tick");
    util::write_file(dir / "keel/state/ledger.bin", led);
    host::open_ledger();
    host::read_options();
    check("options file is made",
        !host::options.developer && has(util::read_file(host::root + L"\\keel.ini"), "save_backups = 5"));
    check("changing commands are for developers", has(cmd("set GameEngine Health 1"), "developer = true"));
    host::options.developer = true;
    host::guard(nullptr, "startup checks", [] { host::notify("Keel", "too early to draw", 1); });
    check("a message before the start is only written down", has(cmd("log 3"), "too early to draw"));
    host::survey();
    host::start_mods();
    int base = strings;
    test_script_hooks();
    test_native_hooks();
    test_late_binding();
    test_detours();
    test_commands();
    check("no engine strings leaked or freed twice", strings == base);
    if (strings != base) printf("strings %d -> %d\n", base, strings);
    test_content(dir);
    test_manager_live(dir);
    if (c > 1) test_mods(dir, v[1]);
    // files still mapped by this process stay in temp
    test_manager(check);
#ifdef HAVE_TEST_CLI
    test_cli(check);
#endif
#ifdef HAVE_TEST_SDK
    test_sdk(check);
#endif
#ifdef HAVE_TEST_SCRIPT
    test_script(check);
#endif
    printf("%d checks, %d failed\n", ran, failed);
    fflush(stdout);
    std::error_code ec;
    fs::remove_all(dir, ec);
    return failed != 0;
}
