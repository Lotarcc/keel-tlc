// Lua mods. Adds classes with every kind of property to the stand-in engine of test_main.cpp and runs scripts against them.
#include "hooks.h"
#include "internal.h"
#include "script_internal.h"
#include "script.h"
#include "util.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>
using namespace ue;
namespace fs = std::filesystem;

static void (*check)(const char*, bool);

// ---------------------------------------------------------------- more of the engine
static UClass *c_class, *c_func;
static UObject* package;
static void **obj_vt, *vt[128];
static FName nm(const std::string& s) {
    FName n;
    find_name(s, n);
    return n;
}
static UObject* add(size_t size, const char* n, UClass* cls) {
    auto o = (UObject*)calloc(1, size);
    o->vt = obj_vt;
    o->cls = cls;
    o->name = nm(n);
    o->outer = package;
    o->index = g.objects->num;
    g.objects->chunks[0][g.objects->num++].obj = o;
    return o;
}
static void destroy(UObject* o) { g.objects->chunks[0][o->index].flags_ref |= (int64_t)IF_Dead << 32; }
static UClass* make_class(const char* n, UStruct* super) {
    auto c = (UClass*)add(sizeof(UClass), n, c_class);
    c->super = super;
    c->size = (std::max)(super ? super->size : 0, (int)sizeof(UObject)); // the stand-in for Object has none
    c->cdo = add(0x400, (std::string("Default__") + n).c_str(), c);
    c->cdo->flags = RF_CDO;
    return c;
}
static UStruct* make_struct(const char* n) {
    return (UStruct*)add(sizeof(UStruct), n, make_class("ScriptStruct", nullptr));
}
struct Enum : UObject {
    std::vector<std::string>* names;
};
static UObject* make_enum(const char* n, std::vector<std::string> names) {
    auto e = (Enum*)add(sizeof(Enum), n, find_class("Object"));
    e->names = new std::vector<std::string>(std::move(names));
    return e;
}
static FProperty* prop(UStruct* s, const char* type, const char* n, int size, uint64_t flags = 0, void* sub0 = nullptr,
    void* sub1 = nullptr, int dim = 1) {
    static FProperty* str = [] {
        FuncSpec f;
        f.parse("KismetStringLibrary.Conv_StringToName");
        return find_function(f)->props;
    }();
    auto p = (FProperty*)calloc(1, sizeof(FProperty));
    auto c = (FFieldClass*)calloc(1, sizeof(FFieldClass));
    c->name = nm(type);
    bool text = !strcmp(type, "StrProperty"), array = !strcmp(type, "ArrayProperty");
    p->vt = text ? str->vt : vt;
    p->cls = c;
    p->name = nm(n);
    p->array_dim = dim;
    p->elem_size = size;
    p->pflags = flags | CPF_ZeroCtor | (text || array ? 0 : CPF_Pod | CPF_NoDtor);
    int align = size >= 8 ? 8 : size >= 4 ? 4 : 1;
    p->offset = (s->size + align - 1) & ~(align - 1);
    s->size = p->offset + size * dim;
    if (sub0) p->sub0 = sub0;
    p->sub1 = sub1;
    FProperty** t = &s->props;
    while (*t) t = (FProperty**)&(*t)->next;
    return *t = p;
}
static FProperty* item(
    const char* type, int size, void* sub0 = nullptr, void* sub1 = nullptr) { // the inner one of an array
    UStruct s{};
    return prop(&s, type, "Item", size, 0, sub0, sub1);
}
static const uint64_t In = CPF_Parm, Out = CPF_Parm | CPF_Out, Ret = CPF_Parm | CPF_Out | CPF_Return,
                      ConstRef = Out | 2;
static UFunction* func(UClass* c, const char* n, ExecFn f, std::vector<std::function<void(UFunction*)>> params = {}) {
    auto x = (UFunction*)add(sizeof(UFunction), n, c_func);
    x->outer = c;
    x->func = f;
    x->fflags = FUNC_Native;
    x->ret_offset = 0xFFFF;
    for (auto& p : params) p(x);
    for (auto p = x->props; p; p = (FProperty*)p->next) {
        ++x->nparms;
        x->parms_size = (uint16_t)(p->offset + p->elem_size);
        if (p->pflags & CPF_Return) x->ret_offset = (uint16_t)p->offset;
    }
    x->next = c->children;
    c->children = x;
    return x;
}
// Functions here are only called through ProcessEvent, so that their parameters lie ready in s.locals.
template <class T> static T& arg(FFrame& s, int offset) {
    auto p = s.node->props;
    for (; p->offset != offset; p = (FProperty*)p->next) {}
    if (p->pflags & CPF_Out)
        for (auto o = s.outs; o; o = o->next)
            if (o->prop == p) return *(T*)o->addr;
    return *(T*)(s.locals + offset);
}

struct V3 {
    double x, y, z;
};
struct Quat {
    double x, y, z, w;
};
struct Trafo {
    Quat q;
    V3 at, scale;
};
static UObject *actor, *other, *world, *pawn;
static Trafo spawned;
static UObject* new_actor;
static std::function<void()> in_call; // what happens while the game runs Callback()

static void export_text(FProperty* p, FString& out, const void* v, int, const void*, UObject*, int, UObject*) {
    auto t = prop_type(p);
    std::string s = "()";
    if (t == "EnumProperty" || (t == "ByteProperty" && p->sub0)) {
        auto& n = *((Enum*)(t[0] == 'E' ? p->sub1 : p->sub0))->names;
        auto i = *(uint8_t*)v;
        s = i < n.size() ? n[i] : "(INVALID)";
    } else if (t == "ByteProperty")
        s = std::to_string(*(uint8_t*)v);
    else if (t == "TextProperty")
        s = *(wchar_t**)v ? util::narrow(*(wchar_t**)v) : R"(NSLOCTEXT("menu", "key", "say \"hi\""))";
    else if (t == "WeakObjectProperty")
        s = *(UObject**)v ? "Class'" + path(*(UObject**)v) + "'" : "None";
    else if (t == "SoftObjectProperty")
        s = *(uint32_t*)v ? str(*(FName*)v) : "None";
    else if (t == "MapProperty")
        s = "((\"a\",1))";
    auto w = util::widen(s);
    out = {_wcsdup(w.c_str()), (int)w.size() + 1, (int)w.size() + 1}; // the stand-in frees strings with free()
}
static const wchar_t* import_text(FProperty* p, const wchar_t* text, void* v, int, UObject*, int, void*) {
    auto t = prop_type(p);
    auto s = util::narrow(text);
    auto end = text + wcslen(text);
    if (t == "ArrayProperty") {
        if (s.size() < 2 || s[0] != '(') return nullptr;
        int n = s != "()", deep = 0;
        bool quoted = false;
        for (char c : s) {
            if (c == '"') quoted = !quoted;
            if (quoted) continue;
            deep += (c == '(') - (c == ')');
            n += c == ',' && deep == 1;
        }
        auto& a = *(TArray<uint8_t>*)v;
        free(a.data);
        a = {(uint8_t*)calloc(n + 1, ((FProperty*)p->sub1)->elem_size), n, n};
        return end;
    }
    if (t == "EnumProperty" || (t == "ByteProperty" && p->sub0)) {
        auto& n = *((Enum*)(t[0] == 'E' ? p->sub1 : p->sub0))->names;
        for (size_t i = 0; i < n.size(); ++i)
            if (n[i] == s) return *(uint8_t*)v = (uint8_t)i, end;
        return nullptr;
    }
    if (t == "TextProperty") return *(wchar_t**)v = _wcsdup(text), end;
    if (t == "WeakObjectProperty") return *(UObject**)v = s == "None" ? nullptr : find_object(s), end;
    if (t == "SoftObjectProperty") return *(FName*)v = s == "None" ? FName{} : nm(s), end;
    return nullptr;
}

static void build() {
    c_class = find_class("Class");
    c_func = find_class("Function");
    obj_vt = ((UObject*)find_class("KismetMathLibrary")->cdo)->vt;
    vt[PV_Export] = (void*)&export_text;
    vt[PV_Import] = (void*)&import_text;
    vt[PV_Destroy] = (void*)+[](FProperty* p, void* v) { // lists only
        auto& a = *(TArray<uint8_t>*)v;
        free(a.data);
        a = {};
    };
    package = find_class("Object")->outer;
    auto object = find_class("Object");
    auto vector = make_struct("Vector"), quat = make_struct("Quat"), trafo = make_struct("Transform"),
         mix = make_struct("Mix");
    for (auto n : {"X", "Y", "Z"}) prop(vector, "DoubleProperty", n, 8);
    for (auto n : {"X", "Y", "Z", "W"}) prop(quat, "DoubleProperty", n, 8);
    prop(trafo, "StructProperty", "Rotation", 32, 0, quat);
    prop(trafo, "StructProperty", "Translation", 24, 0, vector);
    prop(trafo, "StructProperty", "Scale3D", 24, 0, vector);
    auto mode = make_enum("EMode", {"Off", "Slow", "Fast"});
    prop(mix, "IntProperty", "Count", 4);
    prop(mix, "StructProperty", "Where", 24, 0, vector);
    prop(mix, "StrProperty", "Label", 16);
    auto bit = prop(mix, "BoolProperty", "Open", 1);
    bit->b = {1, 0, 2, 2};

    auto base = make_class("Actor", object), a = make_class("LuaActor_C", base);
    prop(a, "FloatProperty", "Health", 4);
    prop(a, "DoubleProperty", "Speed", 8);
    prop(a, "IntProperty", "Score", 4);
    prop(a, "Int8Property", "Tiny", 1);
    prop(a, "Int16Property", "Short", 2);
    prop(a, "UInt16Property", "UShort", 2);
    prop(a, "UInt32Property", "UWide", 4);
    prop(a, "Int64Property", "Wide", 8);
    prop(a, "UInt64Property", "UHuge", 8);
    prop(a, "ByteProperty", "Byte", 1);
    prop(a, "ByteProperty", "OldMode", 1, 0, mode);
    prop(a, "EnumProperty", "Mode", 1, 0, nullptr, mode);
    bit = prop(a, "BoolProperty", "bLocked", 1);
    bit->b = {1, 0, 8, 8};
    prop(a, "StrProperty", "Title", 16);
    prop(a, "NameProperty", "Tag", 8);
    prop(a, "TextProperty", "Shown", 8);
    prop(a, "ObjectProperty", "Friend", 8, 0, a);
    prop(a, "ClassProperty", "Kind", 8, 0, c_class, a);
    prop(a, "WeakObjectProperty", "Weak", 8, 0, a);
    prop(a, "SoftObjectProperty", "Asset", 8, 0, object);
    prop(a, "StructProperty", "Place", 24, 0, vector);
    prop(a, "StructProperty", "Mixed", 64, 0, mix);
    prop(a, "ArrayProperty", "Numbers", 16, 0, nullptr, item("IntProperty", 4));
    prop(a, "ArrayProperty", "Words", 16, 0, nullptr, item("StrProperty", 16));
    prop(a, "ArrayProperty", "Modes", 16, 0, nullptr, item("EnumProperty", 1, nullptr, mode));
    prop(a, "ArrayProperty", "Places", 16, 0, nullptr, item("StructProperty", 24, vector));
    prop(a, "ArrayProperty", "Friends", 16, 0, nullptr, item("ObjectProperty", 8, a));
    prop(a, "IntProperty", "Four", 4, 0, nullptr, nullptr, 4);
    prop(a, "MapProperty", "Map", 80, 0, item("NameProperty", 8), item("IntProperty", 4));
    prop(a, "MulticastInlineDelegateProperty", "OnOpened", 16);

    using P = std::function<void(UFunction*)>;
    auto p = [](const char* t, const char* n, int size, uint64_t f, void* s0 = nullptr, void* s1 = nullptr) -> P {
        return [=](UFunction* fn) { prop(fn, t, n, size, f, s0, s1); };
    };
    // void Move(FVector To, float Speed, bool& Moved, int& Steps) -> FVector
    func(a, "Move",
        [](void*, FFrame& s, void* r) {
            auto to = arg<V3>(s, 0);
            arg<bool>(s, 28) = to.x != 0;
            arg<int>(s, 32) += 10;
            *(V3*)r = {to.x * arg<float>(s, 24), to.y, to.z};
        },
        {p("StructProperty", "To", 24, ConstRef, vector), p("FloatProperty", "Speed", 4, In),
            p("BoolProperty", "Moved", 1, Out), p("IntProperty", "Steps", 4, Out),
            p("StructProperty", "ReturnValue", 24, Ret, vector)});
    for (auto q = ((UFunction*)a->children)->props; q; q = (FProperty*)q->next)
        if (prop_type(q) == "BoolProperty") q->b = {1, 0, 1, 255};
    func(a, "Sum",
        [](void*, FFrame& s, void* r) {
            auto& l = arg<TArray<int>>(s, 0);
            for (int i = 0; i < l.num; ++i) *(int*)r += l.data[i];
        },
        {p("ArrayProperty", "List", 16, In, nullptr, item("IntProperty", 4)), p("IntProperty", "ReturnValue", 4, Ret)});
    func(a, "Callback", [](void*, FFrame&, void*) {
        if (in_call) in_call();
    });
    func(a, "Damage",
        [](void* o, FFrame& s, void* r) {
            auto h = (float*)((char*)o + find_prop(((UObject*)o)->cls, "Health")->offset);
            *h -= arg<float>(s, 0);
            *(int*)r = 1;
        },
        {p("FloatProperty", "Amount", 4, In), p("ObjectProperty", "Causer", 8, In, a),
            p("IntProperty", "ReturnValue", 4, Ret)});
    func(a, "Crash", [](void*, FFrame&, void*) { *(volatile int*)8 = 1; });
    func(a, "Destroy", [](void* o, FFrame&, void*) { destroy((UObject*)o); });
    actor = add(0x600, "Actor_1", a);
    other = add(0x600, "Actor_2", a);

    // what the example HelloLua uses
    static UObject* bulb;
    auto light = make_class("PointLightComponent", object), lamp = make_class("PointLight", base);
    prop(lamp, "ObjectProperty", "PointLightComponent", 8, 0, light);
    bulb = add(0x100, "Bulb", light);
    prop(light, "FloatProperty", "Intensity", 4);
    auto color = make_struct("LinearColor");
    for (auto n : {"R", "G", "B", "A"}) prop(color, "FloatProperty", n, 4);
    func(light, "SetMobility", [](void*, FFrame&, void*) {},
        {p("ByteProperty", "NewMobility", 1, In, make_enum("EMobility", {"Static", "Movable"}))});
    func(light, "SetIntensity",
        [](void* o, FFrame& s, void*) {
            *(float*)((char*)o + find_prop(((UObject*)o)->cls, "Intensity")->offset) = arg<float>(s, 0);
        },
        {p("FloatProperty", "NewIntensity", 4, In)});
    func(light, "SetAttenuationRadius", [](void*, FFrame&, void*) {}, {p("FloatProperty", "NewRadius", 4, In)});
    func(light, "SetLightColor", [](void*, FFrame&, void*) {},
        {p("StructProperty", "NewLightColor", 16, In, color), p("BoolProperty", "bSRGB", 1, In)});
    ((FProperty*)((UFunction*)light->children)->props->next)->b = {1, 0, 1, 255};
    func(base, "K2_DestroyActor", [](void* o, FFrame&, void*) { destroy((UObject*)o); });

    auto pc = make_class("Pawn", object), stat = make_class("GameplayStatics", object),
         sys = make_class("KismetSystemLibrary", object);
    pawn = add(0x100, "Pawn_1", pc);
    func(pc, "K2_GetActorLocation", [](void*, FFrame&, void* r) { *(V3*)r = {100, 200, 300}; },
        {p("StructProperty", "ReturnValue", 24, Ret, vector)});
    for (auto n : {"GetPlayerPawn", "GetPlayerController"})
        func(stat, n, [](void*, FFrame& s, void* r) { *(UObject**)r = arg<UObject*>(s, 0) == world ? pawn : nullptr; },
            {p("ObjectProperty", "WorldContextObject", 8, In, object), p("IntProperty", "PlayerIndex", 4, In),
                p("ObjectProperty", "ReturnValue", 8, Ret, pc)});
    func(stat, "BeginDeferredActorSpawnFromClass",
        [](void*, FFrame& s, void* r) {
            spawned = arg<Trafo>(s, 16);
            *(UObject**)r = new_actor = add(0x600, "Spawned", arg<UClass*>(s, 8));
            if (auto x = find_prop(new_actor->cls, "PointLightComponent"))
                *(UObject**)((char*)new_actor + x->offset) = bulb;
        },
        {p("ObjectProperty", "WorldContextObject", 8, In, object),
            p("ClassProperty", "ActorClass", 8, In, c_class, base),
            p("StructProperty", "SpawnTransform", 88, ConstRef, trafo),
            p("EnumProperty", "CollisionHandlingOverride", 1, In, nullptr,
                make_enum("ESpawn", {"Undefined", "AlwaysSpawn"})),
            p("ObjectProperty", "ReturnValue", 8, Ret, object)});
    func(stat, "FinishSpawningActor", [](void*, FFrame& s, void* r) { *(UObject**)r = arg<UObject*>(s, 0); },
        {p("ObjectProperty", "Actor", 8, In, object), p("StructProperty", "SpawnTransform", 88, ConstRef, trafo),
            p("ObjectProperty", "ReturnValue", 8, Ret, object)});
    func(sys, "LoadAsset_Blocking",
        [](void*, FFrame& s, void* r) { *(UObject**)r = find_object(str(arg<FName>(s, 0))); },
        {p("SoftObjectProperty", "Asset", 8, In, object), p("ObjectProperty", "ReturnValue", 8, Ret, object)});
}
static void enter_world(bool on) {
    static UObject* view = [] {
        auto w = make_class("World", find_class("Object")), v = make_class("GameViewportClient", find_class("Object"));
        prop(v, "ObjectProperty", "World", 8, 0, w);
        world = add(0x100, "Map", w);
        auto o = add(0x100, "Viewport", v);
        *(UObject**)((char*)o + find_prop(v, "World")->offset) = world;
        return o;
    }();
    auto e = game_engine();
    *(UObject**)((char*)e + find_prop(e->cls, "GameViewport")->offset) = on ? view : nullptr;
}

// ---------------------------------------------------------------- running scripts
static KeelMod mod;
static const script::Limits quick{300, 300, 200};
static KeelApi api;
static std::vector<std::string> lines; // what was logged; errors begin with "! "
static fs::path folder;
static std::string all() {
    std::string s;
    for (auto& l : lines) s += (s.empty() ? "" : "|") + l;
    lines.clear();
    return s;
}
static void file(const char* name, const std::string& text) {
    fs::create_directories((folder / name).parent_path());
    util::write_file((folder / name).wstring(), text);
}
static bool load(const std::string& code) {
    file("main.lua", code);
    std::string error;
    mod.active = true;
    bool ok = script::load(&mod, &api, folder.wstring(), error);
    if (!ok) lines.push_back("! " + error);
    return ok;
}
// What the script logged, joined with |, and the error it ended with. It stays loaded with keep.
static std::string go(const std::string& code, bool keep = false) {
    lines.clear();
    bool ok = load("local a = keel.find_first('LuaActor_C')\n" + code);
    if (ok && !keep) script::unload(&mod);
    return all();
}
static bool has(const std::string& s, const char* t) { return s.find(t) != s.npos; }
static void is(const char* what, const std::string& got, const std::string& want) {
    if (got != want) printf("      got   %s\n      want  %s\n", got.c_str(), want.c_str());
    check(what, got == want);
}
static void gives(const char* what, const std::string& code, const std::string& want) { is(what, go(code), want); }
static void fails(const char* what, const std::string& code, const char* want) {
    auto r = go(code);
    if (!has(r, want)) printf("      got   %s\n      want  %s\n", r.c_str(), want);
    check(what, has(r, want));
}
static void tick(int n = 1, float dt = 0.1f) {
    while (n--) host::tick(dt);
}
static bool survives(const std::string& code, double seconds, const char* want) { // ends in time, and says so
    lines.clear();
    auto t = GetTickCount64();
    load(code);
    script::unload(&mod);
    double took = (GetTickCount64() - t) / 1000.0;
    auto r = all();
    bool ok = took < seconds && has(r, want);
    if (!ok) printf("      %.1f s, %s\n", took, r.substr(0, 500).c_str());
    return ok;
}

static void test_values() {
    gives("numbers", R"(a.Health = 12.5; a.Speed = 3; a.Score = -7; a.Tiny = -128; a.Short = 32767; a.UShort = 65535
        a.UWide = 4294967295; a.Wide = math.mininteger; a.UHuge = -1; a.Byte = 255
        keel.log(a.Health, a.Speed, a.Score, a.Tiny, a.Short, a.UShort, a.UWide, a.Wide == math.mininteger, a.UHuge, a.Byte)
        a.Score = 4.0; keel.log(a.Score, math.type(a.Score)))",
        "12.5 3.0 -7 -128 32767 65535 4294967295 true -1 255|4 integer");
    fails("whole numbers only", "a.Score = 1.5",
        "main.lua:2: 'Score' takes a whole number from -2147483648 to 2147483647, got the number 1.5");
    fails("out of range", "a.Byte = 256", "'Byte' takes a whole number from 0 to 255, got the number 256");
    fails("too small", "a.Tiny = -129", "'Tiny' takes a whole number from -128 to 127, got the number -129");
    fails("text is no number", "a.Health = '5'", "'Health' takes a number, got the text \"5\"");
    fails("nil is no number", "a.Health = nil", "'Health' takes a number, got nil");
    gives("bool, one bit of a byte", "a.bLocked = true; local x = a.bLocked; a.bLocked = false; keel.log(x, a.bLocked)",
        "true false");
    check("other bits stay", ((uint8_t*)actor)[find_prop(actor->cls, "bLocked")->offset] == 0);
    fails("bool only", "a.bLocked = 1", "'bLocked' takes true or false, got the number 1");
    gives("text and names",
        R"(a.Title = 'h\u{e9}llo'; a.Tag = 'Blue'; keel.log(a.Title, a.Tag, #a.Title); a.Title = 5; keel.log(a.Title)
        a.Tag = ''; keel.log(a.Tag); a.Title = ''; keel.log('[' .. a.Title .. ']'))",
        "h\xC3\xA9llo Blue 6|5|None|[]");
    gives("text for the player", R"(keel.log(a.Shown); a.Shown = 'a "b" \\ c'; keel.log(a.Shown))",
        "say \"hi\"|a \"b\" \\ c");
    fails("zero byte", "a.Title = 'a\\0b'", "zero byte");
    gives("enums", "a.Mode = 'Fast'; a.OldMode = 'Slow'; keel.log(a.Mode, a.OldMode); a.Mode = 1; keel.log(a.Mode)",
        "Fast Slow|Slow");
    fails("unknown choice", "a.Mode = 'Warp'",
        "'Mode' takes one of the choices of EnumProperty<EMode>, got the text \"Warp\"");
    gives("structs are read into a fresh table",
        R"(a.Place = {X=1, Y=2, Z=3}; local p = a.Place; p.X = 9; keel.log(a.Place.X, a.Place.Y, a.Place.Z)
        a.Place = {Y=7}; keel.log(a.Place.X, a.Place.Y, a.Place.Z))",
        "1.0 2.0 3.0|1.0 7.0 3.0");
    gives("structs in structs", R"(a.Mixed = {Count=3, Where={Z=5}, Label='x', Open=true}; a.Mixed = {Where={X=1}}
        local m = a.Mixed; keel.log(m.Count, m.Where.X, m.Where.Z, m.Label, m.Open))",
        "3 1.0 5.0 x true");
    fails("unknown member", "a.Place = {W=1}", "'Place' has no 'W'. It has: X, Y, Z");
    fails(
        "a list is no struct", "a.Place = {1, 2, 3}", "'Place' needs names in its table, not a list. It has: X, Y, Z");
    fails("wrong value deep inside", "a.Mixed = {Where={X='far'}}",
        "'Mixed.Where.X' takes a number, got the text \"far\"");
    gives("lists",
        R"(a.Numbers = {5, 6, 7}; local n = a.Numbers; keel.log(#n, n[1], n[3]); a.Numbers = {}; keel.log(#a.Numbers)
        a.Words = {'a,b', 'c'}; keel.log(#a.Words, a.Words[1], a.Words[2]); a.Modes = {'Fast', 'Off'}; keel.log(table.concat(a.Modes, ' '))
        a.Places = {{X=1}, {Y=2}}; keel.log(a.Places[1].X, a.Places[1].Y, a.Places[2].Y); a.Friends = {a}; keel.log(a.Friends[1] == a))",
        "3 5 7|0|2 a,b c|Fast Off|1.0 0.0 2.0|true");
    fails("wrong item", "a.Numbers = {1, 'x'}", "'Numbers[2]' takes a whole number");
    fails(
        "a struct is no list", "a.Numbers = {X=1}", "'Numbers' takes a list such as {1, 2, 3}, not a table with names");
    gives("fixed arrays", "a.Four = {1, 2, 3, 4}; a.Four = {9}; keel.log(table.concat(a.Four, ' '))", "9 2 3 4");
    fails("fixed array too long", "a.Four = {1, 2, 3, 4, 5}", "'Four' takes a list of up to 4");
    gives("objects",
        R"(a.Friend = nil; keel.log(a.Friend); a.Friend = a; keel.log(a.Friend == a, rawequal(a.Friend, a), tostring(a))
        a.Weak = a; keel.log(a.Weak == a); a.Weak = nil; keel.log(a.Weak); a.Kind = keel.class_of(a); keel.log(keel.name(a.Kind))
        local seen = {[a] = 'yes'}; keel.log(seen[a.Friend]); a.Friend = nil)",
        "nil|true true /Script/Mock.Actor_1|true|nil|LuaActor_C|yes");
    fails("wrong class", "a.Friend = keel.find_first('Pawn')",
        "'Friend' takes an object of the class LuaActor_C, got Pawn_1 (Pawn)");
    fails("no object", "a.Friend = {}", "'Friend' takes an object of the class LuaActor_C, got a table");
    gives("soft references are paths",
        "keel.log(a.Asset); a.Asset = '/Game/X.X'; keel.log(a.Asset); a.Asset = nil; keel.log(a.Asset)",
        "nil|/Game/X.X|nil");
    gives("maps come as text", "keel.log(a.Map)", "((\"a\",1))");
    fails("maps are not written from tables", "a.Map = {}",
        "'Map' takes the engine's own notation for MapProperty<NameProperty, IntProperty>");
    fails("events", "local x = a.OnOpened", "'OnOpened' is an event of the game");
    fails("misspelled property", "local x = a.Helth",
        "main.lua:2: there is no property or function 'Helth' on Actor_1 (LuaActor_C). Did you mean 'Health'?");
    fails("misspelled when written", "a.Scor = 1",
        "there is no property 'Scor' on Actor_1 (LuaActor_C). Did you mean 'Score'?");
    fails("no name at all", "local x = a[1]", "a property is asked for by its name, not by the number 1");
    fails("getmetatable shows nothing", "keel.log(getmetatable(a)); getmetatable(a).__index = 1", "object");
    gives("questions about objects",
        R"(keel.log(keel.valid(a), keel.valid(nil), keel.valid(3), keel.name(a), keel.path(a), keel.class_name(a))
        keel.log(keel.is_a(a, 'LuaActor_C'), keel.is_a(a, 'Pawn'), keel.is_a(nil, 'Pawn'), keel.is_a(a, keel.class_of(a))))",
        "true false false Actor_1 /Script/Mock.Actor_1 LuaActor_C|true false false true");
    gives("finding",
        R"(keel.log(#keel.find_all('LuaActor_C'), keel.find_first('Nothing_C'), #keel.find_all('Nothing_C'))
        keel.log(keel.find('/Script/Mock.Actor_2'), keel.find('/No.No'), keel.statics('Pawn'), keel.class_of('Pawn'), keel.statics('No')))",
        "2 nil 0|/Script/Mock.Actor_2 nil /Script/Mock.Default__Pawn /Script/Mock.Pawn nil");
}
static void test_calls() {
    gives("arguments, result and out parameters",
        "local r, moved, steps = a:Move({X=2, Y=1}, 3); keel.log(r.X, r.Y, moved, steps)", "6.0 1.0 true 10");
    gives("out parameters go in, too", "local r, moved, steps = a:Move({}, 3, nil, 5); keel.log(moved, steps)",
        "false 15");
    gives("named parameters", "local r = a:Move{Speed=2, To={X=4}}; keel.log(r.X)", "8.0");
    gives("one struct is not named parameters", "local r, moved = a:Move{X=1, Y=2}; keel.log(r.Y, moved)", "2.0 true");
    gives("a list as argument", "keel.log(a:Sum({1, 2, 3}), a:Sum({}))", "6 0");
    gives("static functions", "keel.log(keel.statics('KismetMathLibrary'):Add_IntInt(40, 2))", "42");
    fails("too many arguments", "a:Damage(1, nil, 3)", "'Damage' takes 2 arguments, got 3. It takes: Amount, Causer");
    fails("wrong argument", "a:Damage('much')", "main.lua:2: 'Amount' takes a number, got the text \"much\"");
    fails("nil where a value belongs", "a:Damage(nil)", "'Amount' takes a number, got nil");
    fails("unknown parameter", "a:Damage{Amont=1}",
        "'Damage' has no parameter 'Amont'. Did you mean 'Amount'? It takes: Amount, Causer");
    fails("dot instead of colon", "a.Damage(1)", "write object:Damage(...) with a colon, not a dot");
    fails("no such function", "a:Dammage(1)",
        "there is no property or function 'Dammage' on Actor_1 (LuaActor_C). Did you mean 'Damage'?");
    fails("function of another class", "local f = a.Damage; f(keel.find_first('Pawn'), 1)",
        "there is no function 'Damage' on Pawn_1 (Pawn)");
    fails("error text shows the way", "local function hit() a.Nope = 1 end\nlocal function all() hit() end\nall()",
        "main.lua:2: there is no property 'Nope'");
    lines.clear();
    fails("with the calls that led there", "local function hit() a.Nope = 1 end\nlocal function all() hit() end\nall()",
        "\n    main.lua:2: in 'hit'\n    main.lua:3: in 'all'\n    main.lua:4: in the file itself");
    auto gone = add(0x600, "Gone", actor->cls);
    (void)gone;
    gives("destroyed objects",
        R"(local o = keel.find('/Script/Mock.Gone'); local f = o.Damage; o:Destroy(); keel.log(keel.valid(o), tostring(o))
        keel.log(select(2, pcall(function() return o.Health end))); keel.log(select(2, pcall(function() o.Health = 1 end)))
        keel.log(select(2, pcall(f, o, 1))); keel.log(select(2, pcall(function() a.Friend = o end))); keel.log(select(2, pcall(keel.name, o))))",
        "false (an object that no longer exists)|main.lua:3: 'Health' used on an object that no longer exists; check "
        "it with keel.valid|"
        "main.lua:3: 'Health' used on an object that no longer exists; check it with keel.valid|"
        "'Damage' called on an object that no longer exists; check it with keel.valid|"
        "main.lua:4: 'Friend': the object to put there no longer exists|bad argument #1 to '?' (this object no longer "
        "exists; check it with keel.valid)");
}
static void test_events() {
    enter_world(false);
    tick();
    go(R"(
        local n = 0
        keel.on_tick(function(dt) n = n + 1; if n <= 2 then keel.log('tick', dt > 0.09) end end)
        keel.after(0.25, function() keel.log('after') end)
        keel.next_frame(function() keel.log('next') end)
        local e; e = keel.every(0.2, function() keel.log('every'); if n > 4 then keel.remove(e) end end)
        keel.on_ready(function() keel.log('ready', keel.name(keel.player())) end)
        keel.on_world(function(w) keel.log('world', w and keel.name(w)) end)
        local gone = keel.on_tick(function() keel.log('never') end); keel.remove(gone); keel.remove(gone); keel.remove(nil))",
        true);
    is("nothing before the first frame", all(), "");
    tick();
    is("first frame", all(), "next|tick true");
    tick();
    is("second frame", all(), "tick true|every");
    tick(5);
    is("timers", all(), "after|every|every");
    tick(5);
    is("removed from inside", all(), "");
    enter_world(true);
    tick(3);
    is("world and player", all(), "world Map|ready Pawn_1");
    script::unload(&mod);
    enter_world(false);
    tick(3);
    is("silent after unloading", all(), "");

    auto hooked = go(
        R"(keel.hook('LuaActor_C.Damage', function(call) keel.log('before', call.self == a, call.Amount, call.Causer); call.Amount = call.Amount * 2 end,
            function(call) keel.log('after', call.result, #call, call[1]); call.result = 5; Kept = call end)
        a.Health = 100; keel.log(a:Damage(10, a), a.Health)
        local ok, e = pcall(function() return Kept.Amount end); keel.log(e)
        local ok, e = pcall(function() Kept:skip() end); keel.log(e))",
        true);
    is("hooks read and change", hooked,
        "before true 10.0 /Script/Mock.Actor_1|after 1 2 20.0|5 80.0|"
        "main.lua:5: this 'call' is over; it can only be used while the hook runs. Keep the values instead|"
        "main.lua:6: this 'call' is over; it can only be used while the hook runs. Keep the values instead");
    is("skip", go(R"(keel.hook('LuaActor_C.Damage', function(call) call:skip() end, function(call) call.result = 9 end)
        a.Health = 100; keel.log(a:Damage(10), a.Health))"),
        "9 100.0");
    is("hooks go with the mod", go("a.Health = 100; keel.log(a:Damage(10), a.Health)"), "1 90.0");
    fails("skip comes too late", "keel.hook_after('LuaActor_C.Damage', function(call) call:skip() end); a:Damage(1)",
        "! hook LuaActor_C.Damage: main.lua:2: call:skip() works only before the function has run");
    fails("unknown parameter in a hook",
        "keel.hook('LuaActor_C.Damage', function(call) return call.Amout end); a:Damage(1)",
        "the hooked function has no parameter 'Amout'. Did you mean 'Amount'? It has: Amount, Causer");
    fails("wrong type in a hook", "keel.hook('LuaActor_C.Damage', function(call) call.Amount = 'x' end); a:Damage(1)",
        "'Amount' takes a number, got the text \"x\"");
    fails("no such number", "keel.hook('LuaActor_C.Damage', function(call) return call[3] end); a:Damage(1)",
        "has no parameter number 3");
    fails("hook needs a function name", "keel.hook('Damage', print)", "write the function as Class.Function");
    fails("hook needs a function", "keel.hook('A.B')", "bad argument #2 to 'hook' (function expected, got no value)");

    auto say = [](const char* line) { return host::run_command(line); };
    go("keel.command('luahello', 'greets', function(args) if args == 'bad' then error('no') end return 'hello ' .. "
       "args end)",
        true);
    is("commands", say("luahello big world"), "hello big world\n");
    is("failing command", say("luahello bad"), "the command failed; the log says why\n");
    is("and its error", all(), "! command luahello: main.lua:2: no");
    script::unload(&mod);
    check("commands go with the mod", has(say("luahello"), "unknown command"));

    go("keel.on_tick(function() error({}) end); keel.on_tick(function() error(setmetatable({}, {__tostring = "
       "function() return 'odd' end})) end)",
        true);
    tick();
    is("errors that are not text", all(),
        "! on_tick: the script raised an error that is a table\n    main.lua:2: in the function from line 2|! on_tick: "
        "odd\n    main.lua:2: in the function from line 2");
    script::unload(&mod);
    fails("keys",
        "keel.on_key('F6', print); keel.on_key('LeftMouseButton', print, 'Ctrl+shift'); keel.on_key(0x41, print); "
        "keel.on_key('', print); keel.on_key('Spacebar', print); keel.on_key('F66', print)",
        "there is no key 'F66'. Did you mean 'F16' or 'F6'?");
    fails("modifiers", "keel.on_key('F6', print, 'cmd')", "ctrl, shift and alt, joined with +");
    fails("too many callbacks", "for i = 1, 5000 do keel.on_tick(print) end",
        "this mod has 2000 callbacks waiting already");
}
static void test_services() {
    mod.cfg = {
        {"speed.travel", "600"}, {"on", "true"}, {"off", "no"}, {"name", "Ann"}, {"code", "0123"}, {"empty", ""}};
    gives("settings",
        R"(keel.log(keel.config('speed.travel'), keel.config('on'), keel.config('name'), keel.config('nope'), keel.config('nope', 3))
        keel.log(keel.config('off', true), keel.config('code', 'x'), keel.config('name', 7), keel.config('off')))",
        "600 true Ann nil 3|setting name = Ann is not a number, so the default is used|false 0123 7 no");
    gives("remembered values keep their type",
        R"(keel.remember('a', 1.5); keel.remember('b', false); keel.remember('c', '7'); keel.remember('d', 12)
        keel.log(keel.recall('a'), keel.recall('b'), math.type(keel.recall('c')), keel.recall('c'), math.type(keel.recall('d')), keel.recall('e'))
        keel.remember('d'); keel.log(keel.recall('d')))",
        "1.5 false nil 7 integer nil|nil");
    gives("remembered across a reload", "keel.log(keel.recall('a'))", "1.5");
    fails("not a store", "for i = 1, 2000 do keel.remember('k' .. i, i) end", "remember is for a few small values");
    mod.user_cfg = (folder / "player.ini").wstring();
    gives("changing a setting tells the mod itself",
        R"(keel.on_config(function() keel.log('changed', keel.config('speed.travel')) end); keel.set_config('speed.travel', 0.1)
        keel.set_config('on', false); keel.log(keel.config('on')))",
        "changed 0.1|changed 0.1|false");
    fails("a setting cannot be a table", "keel.set_config('x', {})",
        "bad argument #2 to 'set_config' (text, number or boolean expected, got table)");
    file("texts/list.txt", "\xEF\xBB\xBFone\ntwo");
    gives("files of the mod",
        R"(keel.log(keel.read_text('texts/list.txt') == 'one\ntwo'); keel.log(keel.read_text('none.txt')))",
        "true|nil none.txt is not there");
    enter_world(true);
    tick();
    gives("spawn",
        R"(local o = keel.spawn('LuaActor_C', {location={X=1, Y=2, Z=3}, rotation={Yaw=90}, scale=2}); keel.log(keel.name(o), keel.class_name(o)))",
        "Spawned LuaActor_C");
    check("where it was asked for", spawned.at.x == 1 && spawned.at.z == 3 && spawned.scale.y == 2 &&
                                        fabs(spawned.q.z - 0.70710678) < 1e-6 &&
                                        fabs(spawned.q.w - 0.70710678) < 1e-6 && spawned.q.x == 0);
    fails("spawn: unknown class", "keel.spawn('Nope_C')", "spawn: the class 'Nope_C' is not loaded");
    fails("spawn: unknown option", "keel.spawn('LuaActor_C', {at={}})",
        "spawn: 'at' is not one of location, rotation, scale");
    fails(
        "spawn: not an actor", "keel.spawn('Pawn')", "'ActorClass' takes a class of the kind Actor, got Pawn (Class)");
    gives("world, player and controller", "keel.log(keel.world(), keel.player(), keel.controller())",
        "/Script/Mock.Map /Script/Mock.Pawn_1 /Script/Mock.Pawn_1");
    gives("load", "keel.log(keel.load('/Script/Mock.Pawn'), keel.load('/Game/No.No'))", "/Script/Mock.Pawn nil");
    gives("own and keep", "keel.log(keel.keep(a) == a, keel.own(nil), keel.keep(nil))", "true nil nil");
    enter_world(false);
    tick();
    fails("spawn: too early", "keel.spawn('LuaActor_C')", "spawn: there is no world yet");
    gives("no player", "keel.log(keel.player(), keel.world())", "nil nil");
    gives("the rest",
        "keel.notify('hello', 2); keel.notify(5); keel.warn('careful', nil, 1); print('a', 'b\\n'); "
        "keel.log(keel.mod_running('Nobody'), keel.version)",
        std::string("(hello 2)|(5 4)|careful nil 1|a b|false ") + api.keel_version());
}
static void test_modules() {
    file("part.lua", "Loaded = (Loaded or 0) + 1\nreturn {n = Loaded, name = ...}");
    file("lib/deep.lua", "return 'deep'");
    file("silent.lua", "");
    file("loop.lua", "require 'loop'");
    file("broken.lua", "\n\nlocal x = = 1");
    file("raises.lua", "\nerror('inside')");
    file("bytecode.lua", "\x1bLua");
    gives("require",
        "local p = require 'part'; keel.log(p.n, p.name, require('part') == p, require 'lib.deep', require 'lib/deep', "
        "require 'silent')",
        "1 part true deep deep true");
    fails("not there", "require 'missing'", "main.lua:2: require: missing.lua is not there");
    fails("needs itself", "require 'loop'", "loop.lua:1: 'loop' is required while it is still loading");
    fails("syntax error names file and line", "require 'broken'", "broken.lua:3: unexpected symbol near '='");
    fails("error inside", "require 'raises'", "raises.lua:2: inside");
    fails("no bytecode", "require 'bytecode'", "attempt to load a binary chunk");
    util::write_file((folder / "../outside.lua").wstring(), "return 'escaped'");
    for (auto n : {"../outside", "..\\\\outside", "...outside", "/outside", "lib/../../outside", "C:/x", "x:y", "", ".",
             "lib.", "outside\\0x", "con:", "a*b", " part"}) {
        auto r = go(std::string("local ok, e = pcall(require, '") + n + "'); keel.log(ok, e)");
        bool ok = r.starts_with("false ");
        if (!ok) printf("      require '%s': %s\n", n, r.c_str());
        check("require stays in the folder", ok);
        r = go(std::string("local ok, e, m = pcall(keel.read_text, '") + n + ".lua'); keel.log(not ok or e == nil)");
        if (r != "true") printf("      read_text '%s': %s\n", n, r.c_str());
        check("so does read_text", r == "true");
    }
    // a link in the folder that leads out of it
    fs::create_directories(folder / "../elsewhere");
    util::write_file((folder / "../elsewhere/secret.txt").wstring(), "secret");
    auto line = L"cmd /c mklink /J \"" + (folder / "door").wstring() + L"\" \"" +
                fs::weakly_canonical(folder / "../elsewhere").wstring() + L"\" >nul 2>nul";
    _wsystem(line.c_str());
    if (fs::exists(folder / "door/secret.txt"))
        gives("links do not lead out", "keel.log(keel.read_text('door/secret.txt'))",
            "nil door/secret.txt is a link that leads out of the mod's folder");
    else
        printf("      (no link could be made; that check is left out)\n");
    RemoveDirectoryW((folder / "door").c_str());
}
static void test_sandbox() {
    gives("what is not there", R"(local gone = {}
        for _, n in ipairs{'io', 'package', 'dofile', 'loadfile', 'loadstring', 'module', 'warn', 'setfenv'} do if _G[n] ~= nil then gone[#gone + 1] = n end end
        for _, n in ipairs{'execute', 'remove', 'rename', 'getenv', 'tmpname', 'exit', 'setlocale'} do if os[n] ~= nil then gone[#gone + 1] = 'os.' .. n end end
        for n in pairs(debug) do if n ~= 'traceback' then gone[#gone + 1] = 'debug.' .. n end end
        if string.dump or ('').dump then gone[#gone + 1] = 'dump' end
        keel.log(#gone, table.concat(gone, ' ')))",
        "0 ");
    gives("the globals are these",
        R"(local n = {} for k in pairs(_G) do n[#n + 1] = k end table.sort(n) keel.log(table.concat(n, ' ')))",
        "_G _VERSION assert collectgarbage coroutine debug error getmetatable ipairs keel load math next os pairs "
        "pcall print rawequal rawget rawlen rawset "
        "require select setmetatable string table tonumber tostring type utf8 xpcall");
    gives("no bytecode",
        R"(keel.log(load('\27Lua')); keel.log(load('\27Lua', 'x', 'b')); keel.log(load(function() return '\27Lua' end, 'x', 'bt')))",
        "nil attempt to load a binary chunk (mode is 't')|nil attempt to load a binary chunk (mode is 't')|nil attempt "
        "to load a binary chunk (mode is 't')");
    gives("load works for text",
        "keel.log(load('return 1 + 1')(), load('return x', 'n', 't', {x = 5})(), load('return keel ~= nil')(), load('x "
        "x'))",
        "2 5 true nil [string \"x x\"]:1: syntax error near 'x'");
    fails("the metatable of texts is hidden", "keel.log(getmetatable('')); setmetatable('', {})", "false");
    fails("finalizers", "setmetatable({}, {__gc = function() while true do end end})",
        "__gc is not available to Keel mods");
    gives("added later they do nothing",
        "local m = {}; setmetatable({}, m); m.__gc = function() while true do end end; for i = 1, 3e5 do local t = {i} "
        "end; keel.log(collectgarbage(), 'fine')",
        "0 fine");
    gives("collectgarbage",
        "collectgarbage('stop'); keel.log(collectgarbage('count') > 10, pcall(collectgarbage, 'nonsense'))",
        "true false bad argument #1 to '?' (invalid option 'nonsense')");
    gives("coroutines",
        R"(local co = coroutine.wrap(function(x) for i = 1, 3 do x = coroutine.yield(x + i) end return 'end' end)
        keel.log(co(1), co(10), co(20), co(0)); keel.log(pcall(co))
        local c = coroutine.create(function() local x <close> = setmetatable({}, {__close = function() keel.log('closed') end}); coroutine.yield(1) end)
        coroutine.resume(c); keel.log(coroutine.close(c), coroutine.status(c)); keel.log(coroutine.resume(c))
        keel.log(coroutine.resume(coroutine.create(function() error('x') end)))
        keel.log(pcall(coroutine.wrap(function() pcall(coroutine.yield, 1); error({}) end)))
        keel.log(select('#', pcall(function(...) return ... end, 1, nil, nil)), xpcall(error, function(m) return 'handled ' .. m end, 'y')))",
        "2 12 23 end|false cannot resume dead coroutine|closed|true dead|false cannot resume dead coroutine|false "
        "main.lua:6: x|true 1|4 false handled y");
    std::string dates =
        "for c = 32, 126 do pcall(os.date, '%' .. string.char(c)); pcall(os.date, '!%' .. string.char(c), 0); "
        "pcall(os.date, '%E' .. string.char(c)); pcall(os.date, '%O' .. string.char(c)) end "
        "pcall(os.date, '%c', math.maxinteger); pcall(os.date, '%c', -1); pcall(os.date, '*t', math.mininteger); "
        "pcall(os.time, {year = 1, month = 1, day = 1}); keel.log('fine')";
    gives("strange dates", dates, "fine");
    gives("one mod cannot see the other", "Global = 1; string.format = nil; keel.log(Global)", "1");
    gives("even if it changed the libraries", "keel.log(Global, string.format('%d', 1))", "nil 1");

    // running for ever: every way to do so must end, and in the time it says
    auto loop = [](const char* what, const std::string& code, double seconds = 1.5) {
        check(what, survives(code, seconds, "ran for more than 0.3 seconds and was stopped"));
    };
    loop("endless loop", "while true do end");
    loop("in pcall", "while true do pcall(function() while true do end end) end");
    loop("in pcall in pcall", "local function f() while true do pcall(f) end end f()");
    loop("in the handler of xpcall", "xpcall(function() while true do end end, function() while true do end end)");
    loop("in a coroutine", "while true do coroutine.wrap(function() while true do end end)() end");
    loop("in resume", "while true do coroutine.resume(coroutine.create(function() while true do end end)) end");
    loop("in __close",
        "do local x <close> = setmetatable({}, {__close = function() while true do end end}) while true do end end");
    loop("in __close of a coroutine",
        "local f = function() while true do end end; while true do pcall(coroutine.wrap(function() local x <close> = "
        "setmetatable({}, {__close = f}); f() end)) end");
    loop("in coroutine.close", "local f = function() while true do end end; local c = coroutine.create(function() "
                               "local x <close> = setmetatable({}, {__close = f}); coroutine.yield() end) "
                               "coroutine.resume(c) while true do coroutine.close(c) end");
    loop("in a reader for load", "while true do load(function() while true do end end) end");
    loop("in require", "while true do pcall(require, 'spin') end");
    loop("in tostring", "print(setmetatable({}, {__tostring = function() while true do end end}))");
    loop("in an error's text", "error(setmetatable({}, {__tostring = function() while true do end end}))");
    loop("in sort", "table.sort({1, 2, 3}, function() while true do end end)");
    loop("in gsub", "('aaa'):gsub('a', function() while true do end end)");
    loop("a pattern that explodes", "local s = ('a'):rep(3000); s:find(('.-'):rep(30) .. 'b')");
    loop("the same in pcall",
        "local s = ('a'):rep(3000); while true do pcall(string.match, s, ('a*'):rep(30) .. 'b') end");
    loop("gmatch", "for x in (('a'):rep(3000)):gmatch(('.-'):rep(30) .. 'b') do end");
    loop("a long search", "local s = ('a'):rep(1.6e7); while true do s:find(('a'):rep(8e6) .. 'b', 1, true) end");
    loop("table.move", "table.move({}, 1, 2^60 | 0, 2)");
    loop("table.insert with a false length",
        "table.insert(setmetatable({}, {__len = function() return 2^60 | 0 end}), 1, 1)");
    loop("table.concat", "table.concat(setmetatable({}, {__index = function() return '' end}), '', 1, 2^60 | 0)");
    loop("big texts", "local s = ('a'):rep(8e6); while true do local x = s .. 'b' end");
    loop("many callbacks into the game", "local a = keel.find_first('LuaActor_C'); while true do a:Damage(0) end", 5);
    fails("rep of nothing", "keel.log('[' .. (''):rep(2^60 | 0) .. ']')", "[]");
    fails("long class in a pattern", "string.find('a', '[' .. ('b'):rep(1000) .. ']')",
        "a pattern with [ ] may have up to 256 characters");

    go(R"(local function spin() while true do end end
        C = coroutine.create(function() local x <close> = setmetatable({}, {__close = spin}); spin() end); keel.next_frame(function() coroutine.resume(C) end)
        keel.after(0.15, function() keel.log(coroutine.status(C), coroutine.close(C)); keel.log(coroutine.resume(C)) end))",
        true);
    tick(3);
    check("a coroutine that was stopped stays stopped",
        has(all(), "|dead false it was stopped because it ran too long|false cannot resume dead coroutine"));
    script::unload(&mod);
    gives("a hook on what Keel itself uses for names",
        R"(local n = 0; keel.hook('KismetStringLibrary.Conv_StringToName', function(call) n = n + 1; local x = call.InString .. a.Score end)
        pcall(function() return a.SomethingNew1 end); pcall(function() return a.SomethingNew2 end); keel.log(n > 0))",
        "true");
    check("nonsense does no harm", host::guard(&mod, "nonsense", [] {
        script::limits = {60000, 60000, 5000};
        auto r = go(R"(
            math.randomseed(42)
            local co = coroutine.create(function() while true do coroutine.yield() end end)
            local values = {0, -1, 1.5, 2^53, math.maxinteger, math.mininteger, 0/0, 1/0, '', 'x', 'LuaActor_C', 'Health', 'a.b', '%s%d', ('y'):rep(2000), 'a\0b', '\xff\xfe', true, false,
                {}, {1, 2, 3}, {X = 1}, {{}}, print, function() end, a, keel.find_first('Pawn'), keel.class_of('LuaActor_C'), keel.find('/Script/Mock.Vector'), co, setmetatable({}, {__index = a}), string, keel}
            local function any() local v = values[math.random(#values + 1)]; return v end
            local skip = {[print] = true, [keel.log] = true, [keel.warn] = true, [keel.notify] = true, [setmetatable] = true, [rawset] = true, [keel.on_unload] = true, [table.insert] = true, [table.move] = true, [table.remove] = true, [string.rep] = true}
            local all = {}
            for _, lib in ipairs{keel, string, table, math, utf8, os, coroutine, _G, debug} do for _, f in pairs(lib) do if type(f) == 'function' and not skip[f] then all[#all + 1] = f end end end
            local names = {'Health', 'Score', 'Byte', 'Mode', 'OldMode', 'bLocked', 'Title', 'Tag', 'Shown', 'Friend', 'Kind', 'Weak', 'Asset', 'Place', 'Mixed', 'Numbers', 'Words', 'Modes', 'Places', 'Friends', 'Four', 'Map', 'Move', 'Sum', 'Damage'}
            for i = 1, 60000 do
                pcall(all[math.random(#all)], any(), any(), any(), any())
                local n = names[math.random(#names)]
                pcall(function() a[n] = any() end)
                pcall(function() return a[n](a, any(), any(), any()) end)
                pcall(function() return a[any()] end)
            end
            keel.log('survived'))");
        if (!has(r, "survived")) printf("%s\n", r.substr(0, 2000).c_str());
        check("and the script gets to its end", has(r, "survived"));
    }));
    tick(2);
    lines.clear();
    mod.active = true;
    auto t = GetTickCount64();
    script::limits = {};
    fails("memory", "local t = {} while true do t[#t + 1] = ('x'):rep(1000) .. #t end",
        "not enough memory; a script may use 256 MB");
    fails("memory in pcall",
        "local t = {}; local ok, e = pcall(function() while true do t[#t + 1] = ('x'):rep(1000) .. #t end end); t = "
        "nil; keel.log(ok, e)",
        "false not enough memory");
    fails("one big text", "local s = ('x'):rep(2^30 | 0)", "not enough memory");
    fails("deep recursion", "local function f() return 1 + f() end f()", "stack overflow");
    fails("deep recursion through C", "local function f() return ('x'):gsub('x', f) end f()", "C stack overflow");
    fails("deep nesting in the source", "load(('('):rep(1e5))(); ", "attempt to call a nil value");
    fails("coroutines in coroutines", "local function f() return coroutine.wrap(f)() end f()", "C stack overflow");
    script::limits = quick;
    fails("names out of nowhere",
        "for i = 1, 1e6 do pcall(function() return a['n' .. i] end); if i % 10 == 0 then keel.find_first('m' .. i) "
        "end; if i > 200 then return a['x' .. i] end end",
        "this mod asked for 200 names the game does not know");
    printf("      (limits: %.1f s)\n", (GetTickCount64() - t) / 1000.0);
}
static void test_lifetime() {
    lines.clear();
    go("keel.on_unload(function() keel.log('first') end); keel.on_unload(function() keel.log('second'); error('oops') "
       "end)",
        true);
    script::unload(&mod);
    is("goodbyes, last first, whatever one of them does", all(), "second|on_unload: main.lua:2: oops|first");
    script::unload(&mod);
    is("unloading twice", all(), "");
    is("a file that does not compile leaves the old version running",
        (go("keel.on_tick(function() keel.log('old') end)", true), load("x = = 1"), tick(), all()),
        "! main.lua:1: unexpected symbol near '='|old");
    std::string why;
    check("a check runs nothing",
        !script::check(&api, folder.wstring(), why) && why == "main.lua:1: unexpected symbol near '='" &&
            (file("main.lua", "keel.log('ran') error('x')"), script::check(&api, folder.wstring(), why)) &&
            lines.empty());
    load("keel.log('new')");
    tick();
    is("a good one replaces it", all(), "new");
    load("keel.on_unload(function() keel.log('bye') end) keel.on_tick(function() keel.log('zombie') end) "
         "keel.hook('LuaActor_C.Damage', function() keel.log('zombie') end) error('stop')");
    tick();
    is("nothing is left of one that fails", all(), "! main.lua:1: stop");
    go("a:Damage(1)");
    is("no hooks either", all(), "");

    // the mod is switched off while its own callback is running
    in_call = [] { script::unload(&mod); };
    go("keel.on_unload(function() keel.log('bye') end); keel.on_tick(function() keel.log('in'); pcall(function() "
       "a:Callback() end); keel.log('not reached') end)",
        true);
    tick();
    is("unloaded from inside a callback", all(), "in|bye|! on_tick: main.lua:2: the mod was switched off");
    tick();
    is("and gone", all(), "");
    // ... and while it loads, and replaced by a newer one meanwhile
    is("unloaded while it loads", go("keel.log('in'); a:Callback(); keel.log('not reached')"),
        "in|! the mod was switched off while it started");
    in_call = [] {
        in_call = nullptr;
        load("keel.on_tick(function() keel.log('newer') end)");
    };
    go("keel.on_tick(function() a:Callback(); keel.log('not reached') end)", true);
    tick(2);
    check("replaced from inside a callback", has(all(), "newer"));
    script::unload(&mod);

    // callbacks inside callbacks
    in_call = nullptr;
    is("a hook that causes itself runs once",
        go("local n = 0; keel.hook('LuaActor_C.Callback', function() n = n + 1; if n < 100 then a:Callback() end end); "
           "a:Callback(); keel.log(n)"),
        "1");
    is("limits hold across nested callbacks",
        (survives("local a = keel.find_first('LuaActor_C'); keel.hook('LuaActor_C.Damage', function() local t = "
                  "os.clock() while os.clock() - t < 0.1 do end end) while true do a:Damage(0) end",
             1.5, "ran for more than 0.3 seconds")
                ? "yes"
                : "no"),
        "yes");

    script::limits = {};
    go("keel.on_tick(function() while true do end end); keel.on_tick(function() keel.log('other') end)", true);
    auto t = GetTickCount64();
    tick();
    auto took = GetTickCount64() - t;
    is("a callback that runs too long is stopped and not called again", all(),
        "! on_tick: main.lua:2: this ran for more than 1 second and was stopped\n    It will not be called again until "
        "the mod is reloaded.|other");
    check("after one second", took > 900 && took < 1500);
    script::limits = quick;
    tick();
    is("the others go on", all(), "other");
    script::unload(&mod);

    // crashes in the game's code
    go("keel.on_unload(function() keel.log('never') end); keel.on_tick(function() a:Crash() end)", true);
    tick();
    check("a crash stops the mod", !mod.active && mod.faulted);
    script::unload(&mod);
    tick();
    is("its Lua is not used again, but freed", all(), "");
    mod.faulted = mod.cleanup = false;
    load("local a = keel.find_first('LuaActor_C'); keel.hook('LuaActor_C.Damage', function() a:Crash() end); "
         "keel.on_tick(function() pcall(function() a:Damage(1) end); keel.log('not reached') end)");
    tick();
    check("a crash in an inner callback ends the outer one",
        has(all(), "main.lua:1: something this called crashed") && mod.faulted);
    script::unload(&mod);
    std::string error;
    file("main.lua", "keel.find_first('LuaActor_C'):Crash()");
    mod.active = true;
    check("a crash while loading is caught by the host",
        !host::guard(&mod, "load", [&] { script::load(&mod, &api, folder.wstring(), error); }));
    check("and the next version starts", (load("keel.log('fine')"), all()) == "fine");
    script::unload(&mod);
    mod.active = true;

    // memory
    auto heaps = [] { return GetProcessHeaps(0, nullptr); };
    auto before = heaps();
    for (int i = 0; i < 100; ++i) {
        go("keel.on_tick(print); local t = {} for i = 1, 1000 do t[i] = {i} end", i % 2);
        go("error('x')");
    }
    script::unload(&mod);
    lines.clear();
    check("every heap is given back", heaps() == before);
    tick();
    check("no callbacks are left behind",
        std::none_of(host::subs.begin(), host::subs.end(), [](auto& s) { return s->mod == &mod; }));

    static KeelMod second;
    second.name = "Second";
    second.active = true;
    fs::create_directories(folder / "../second");
    util::write_file((folder / "../second/main.lua").wstring(),
        "x = 'second'; local a = keel.find_first('LuaActor_C'); id = keel.hook('LuaActor_C.Damage', function(c) "
        "keel.log(x, c.Amount) end)");
    script::load(&second, &api, (folder / "../second").wstring(), error);
    auto both = go("x = 'first'; for i = 1, 1e4 do keel.remove(i) end; keel.hook('LuaActor_C.Damage', function(c) "
                   "keel.log(x, c.Amount) end); a:Damage(1)",
        true);
    is("two mods side by side; one cannot remove what the other has", both, "second 1.0|first 1.0");
    script::unload(&mod);
    is("and it goes on alone", go("a:Damage(2)"), "second 2.0");
    script::unload(&second);
    lines.clear();
}
static void test_moving() { // from UE4SS
    gives("UE4SS names", R"(require 'keel.ue4ss'
        local pre, post = RegisterHook('/Script/Mock.LuaActor_C:Damage', function(self, amount) print(self:get() == a, amount:get()); amount:set(7) end, function(self) return 3 end)
        a.Health = 100; print(a:Damage(10), a.Health); UnregisterHook('/Script/Mock.LuaActor_C:Damage', pre, post); print(a:Damage(10), a.Health)
        print(FindFirstOf('LuaActor_C') == a, #FindAllOf('LuaActor_C') > 1, FindAllOf('Nope'), StaticFindObject('/Script/Mock.Actor_1') == a, Key.F1, Key.A, Key.NINE)
        RegisterKeyBind(Key.F1, function() end); RegisterKeyBind(Key.F2, {ModifierKey.CONTROL, ModifierKey.SHIFT}, function() end))",
        "true 10.0|3 93.0|1 83.0|true true nil true 112 65 57");
    go("require 'keel.ue4ss'; local n = 0; LoopAsync(100, function() n = n + 1; print('loop', n); return n == 2 end); "
       "ExecuteWithDelay(250, function() print('late') end); ExecuteInGameThread(function() print('now') end)",
        true);
    tick(6);
    is("UE4SS timers", all(), "now|loop 1|loop 2|late");
    script::unload(&mod);
}
static void test_docs(
    const fs::path& repo) { // what the documentation shows must at least be Lua, and the example must run
    std::string doc = util::read_file((repo / "docs/authors/lua.md").wstring()), bad;
    int blocks = 0;
    for (size_t at = 0; (at = doc.find("```lua", at)) != doc.npos;) {
        at = doc.find('\n', at) + 1;
        auto end = doc.find("```", at);
        file("block.lua", "return function() " + doc.substr(at, end - at) + "\nend");
        auto r = go("require 'block'");
        if (!r.empty()) bad += r + "\n";
        ++blocks, at = end + 3;
    }
    if (!bad.empty()) printf("%s", bad.c_str());
    check("the examples in lua.md compile", blocks > 10 && bad.empty());
    lines.clear();
    std::string error;
    enter_world(true);
    bool ok = script::load(&mod, &api, (repo / "examples/HelloLua").wstring(), error);
    if (!ok) printf("      %s\n", error.c_str());
    tick(30);
    auto press = [](int modifiers) {
        for (size_t i = 0; i < host::subs.size(); ++i)
            if (auto s = host::subs[i].get();
                s->mod == &mod && s->kind == host::Key && s->modifiers == modifiers && !s->dead)
                ((KeelEventFn)s->fn)(s->user);
    };
    press(0);
    ok = ok && new_actor->cls == find_class("PointLight") && spawned.at.z == 400 && alive(handle(new_actor));
    press(KEEL_MOD_CTRL);
    ok = ok && !alive(handle(new_actor)) && host::run_command("hellolua") == "0 metres\n";
    auto r = all();
    ok = ok && !has(r, "! ") && has(r, "the player is Pawn") && has(r, "(Lamps: 1 4)");
    if (!ok) printf("      %s\n", r.c_str());
    check("HelloLua runs without an error", ok);
    script::unload(&mod);
    enter_world(false);
    lines.clear();
}

void test_script(void (*c)(const char*, bool)) {
    check = c;
    build();
    api = *host::api();
    api.log = [](KeelMod*, int, const char* s) { lines.push_back(s); };
    api.error = [](KeelMod*, const char* s) { lines.push_back(std::string("! ") + s); };
    api.notify = [](KeelMod*, const char* s, float t) {
        lines.push_back("(" + std::string(s) + " " + std::to_string((int)t) + ")");
    };
    api.keep = [](KeelMod*, KeelObj) { return 1; };
    mod.name = "LuaTest";
    script::limits = quick;
    folder = fs::path(host::root) / "../lua-tests/LuaTest";
    fs::create_directories(folder);
    folder = fs::canonical(folder);
    file("spin.lua", "while true do end");
    test_values();
    test_calls();
    test_events();
    test_services();
    test_modules();
    test_sandbox();
    test_lifetime();
    test_moving();
    test_docs(fs::path(util::widen(__FILE__)).parent_path().parent_path());
    std::error_code ec;
    fs::remove_all(folder.parent_path(), ec);
}
