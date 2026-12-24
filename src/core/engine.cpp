#include "engine.h"
#include "util.h"
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace ue {
Globals g;
uint32_t game_thread = 0;
static uint8_t *text0, *text1;
static FProperty* str_prop; // any FStrProperty, used to let the engine free its own strings
static bool in_text(const void* p) { return p >= text0 && p < text1; }

// Reads memory that may not exist. Never touches guard pages: that would break another thread's stack growth.
static bool readable(const void* p, size_t n) {
    MEMORY_BASIC_INFORMATION m;
    if (!VirtualQuery(p, &m, sizeof m) || m.State != MEM_COMMIT || (m.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    return (uint8_t*)p + n <= (uint8_t*)m.BaseAddress + m.RegionSize;
}
static bool copy(void* d, const void* s, size_t n) {
    if (!readable(s, n)) return false;
    __try {
        memcpy(d, s, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---------------------------------------------------------------- discovery
static bool is_name_block(const void* p) { // FNamePool block 0 always starts with "None", "ByteProperty"
    uint8_t b[20];
    if (((uintptr_t)p & 7) || !copy(b, p, sizeof b)) return false;
    return (*(uint16_t*)b >> 6) == 4 && !memcmp(b + 2, "None", 4) && (*(uint16_t*)(b + 6) >> 6) == 12 &&
           !memcmp(b + 8, "ByteProperty", 12);
}
static bool is_object_array(const ObjArray* a) {
    if (a->num < 1000 || a->num > a->max || a->max > 0x4000000 || a->nchunks < 1 || a->maxchunks > 0x1000) return false;
    if (a->maxchunks != (a->max + 65535) / 65536 || a->nchunks != (a->num + 65535) / 65536) return false;
    ObjItem* c0;
    ObjItem it[64];
    if (!copy(&c0, a->chunks, 8) || !copy(it, c0, sizeof it)) return false;
    int ok = 0;
    for (int i = 0; i < 64; ++i) {
        UObject o;
        if (it[i].obj && copy(&o, it[i].obj, sizeof o)) {
            if (o.index != i) return false;
            ++ok;
        }
    }
    return ok >= 16;
}
static bool is_opcode_table(ExecFn* t) { // unused opcodes all share one handler; used ones are mostly distinct
    ExecFn u = t[0xFE];
    if (!in_text((void*)u)) return false;
    for (int i = 0x74; i < 0xFE; ++i)
        if (t[i] != u) return false;
    std::unordered_set<void*> seen;
    for (int i = 0; i < 0x74; ++i) {
        if (!in_text((void*)t[i])) return false;
        seen.insert((void*)t[i]);
    }
    // EX_Return has no handler: the interpreter loop deals with it
    return seen.size() >= 60 && t[0] != u && t[EX_Nothing] != u;
}
bool discover(uint8_t* mod, std::string& why) {
    auto nt = (IMAGE_NT_HEADERS*)(mod + ((IMAGE_DOS_HEADER*)mod)->e_lfanew);
    auto s = IMAGE_FIRST_SECTION(nt);
    uint8_t *d0 = nullptr, *d1 = nullptr, *end = mod + nt->OptionalHeader.SizeOfImage;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        uint8_t* a = mod + s[i].VirtualAddress;
        if (!memcmp(s[i].Name, ".text", 6)) {
            text0 = a;
            text1 = a + s[i].Misc.VirtualSize;
        }
        if (!memcmp(s[i].Name, ".data", 6)) {
            d0 = a;
            d1 = a + (s[i].Misc.VirtualSize & ~7u);
        }
    }
    if (!text0 || !d0) {
        why = "unexpected executable sections";
        return false;
    }
    Globals f;
    int names = 0, objs = 0, ops = 0;
    for (auto q = (uintptr_t*)d0; (uint8_t*)(q + 256) < d1; ++q) {
        uintptr_t v = *q;
        if (v >= 0x10000 && v < 0x7FFFFFFFFFFF && ((uint8_t*)v < mod || (uint8_t*)v >= end)) {
            if (is_name_block((void*)v)) {
                f.names = (uint8_t**)q;
                ++names;
            }
            if (is_object_array((ObjArray*)q)) {
                f.objects = (ObjArray*)q;
                ++objs;
            }
        }
        // overlapping matches: the first is the start
        if (q[0xFE] == q[0xFD] && in_text((void*)v) && (!ops || q >= (uintptr_t*)f.natives + 256) &&
            is_opcode_table((ExecFn*)q)) {
            f.natives = (ExecFn*)q;
            ++ops;
        }
    }
    if (names != 1 || objs != 1 || ops != 1) {
        why = "engine globals not unique yet (names " + std::to_string(names) + ", objects " + std::to_string(objs) +
              ", opcodes " + std::to_string(ops) + ")";
        return false;
    }
    g = f;
    return true;
}

// ---------------------------------------------------------------- names and objects
std::string str(FName n) {
    uint32_t b = n.id >> 16;
    if (b >= 8192 || !g.names[b]) return "<bad name>";
    const uint8_t* e = g.names[b] + (size_t)(n.id & 0xFFFF) * 2;
    uint16_t h = *(uint16_t*)e;
    size_t len = h >> 6;
    std::string s = (h & 1) ? util::narrow({(wchar_t*)(e + 2), len}) : std::string((char*)e + 2, len);
    if (n.num) s += "_" + std::to_string(n.num - 1);
    return s;
}
static ObjItem* item(int32_t i) {
    return i >= 0 && i < g.objects->num ? &g.objects->chunks[i >> 16][i & 0xFFFF] : nullptr;
}
static bool usable(const ObjItem* it) { return it->obj && !((uint32_t)(it->flags_ref >> 32) & IF_Dead); }
void each_object(const std::function<bool(UObject*)>& f) {
    for (int32_t i = 0, n = g.objects->num; i < n; ++i) {
        auto it = item(i);
        if (usable(it) && !f(it->obj)) return;
    }
}
KeelObj handle(UObject* o) {
    if (!o) return {};
    return {o, o->index, o->name.id, o->name.num, 0};
}
bool alive(const KeelObj& h) {
    if (!h.ptr) return false;
    auto it = item(h.index);
    return it && it->obj == h.ptr && usable(it) && it->obj->name.id == h.name && it->obj->name.num == h.name_num;
}
std::string path(const UObject* o) {
    if (!o) return "None";
    std::vector<const UObject*> c;
    for (; o && c.size() < 64; o = o->outer) c.push_back(o);
    std::string r = str(c.back()->name);
    for (size_t i = c.size() - 1; i-- > 0;) {
        r += (c.size() - 1 - i) == 2 ? ':' : '.';
        r += str(c[i]->name);
    }
    return r;
}
bool is_a(const UStruct* c, FName n) {
    for (int d = 0; c && d < 128; c = c->super, ++d)
        if (c->name == n) return true;
    return false;
}

static UFunction* s2n;
static UObject* s2n_obj;
static UFunction* t2s; // may be missing, then texts are as the engine writes them
static UObject* t2s_obj;
static std::unordered_map<std::string, FName> name_cache;
bool find_name(std::string_view s, FName& out) {
    if (auto i = name_cache.find(std::string(s)); i != name_cache.end()) {
        out = i->second;
        return true;
    }
    if (!s2n || s.empty() || s.size() > 1000) return false;
    struct {
        FString in;
        FName ret;
    } p{};
    std::wstring w = util::widen(s);
    p.in = {w.data(), (int)w.size() + 1, (int)w.size() + 1}; // engine only reads it
    process_event(s2n_obj, s2n, &p);
    out = p.ret;
    name_cache.emplace(s, out);
    return true;
}
UObject* find_object(std::string_view p) {
    size_t cut = p.find_last_of(".:");
    FName id;
    if (!find_name(cut == p.npos ? p : p.substr(cut + 1), id)) return nullptr;
    UObject* r = nullptr;
    std::string want(p);
    each_object([&](UObject* o) {
        if (o->name == id && _stricmp(path(o).c_str(), want.c_str()) == 0) {
            r = o;
            return false;
        }
        return true;
    });
    return r;
}
static bool is_class_object(const UObject* o) {
    static FName id = [] {
        FName n;
        find_name("Class", n);
        return n;
    }();
    return o->cls && is_a(o->cls, id);
}
UClass* find_class(std::string_view n) {
    static std::unordered_map<std::string, KeelObj> cache;
    auto& c = cache[std::string(n)];
    if (alive(c)) return (UClass*)c.ptr;
    UObject* r = nullptr;
    if (n.starts_with('/'))
        r = find_object(n);
    else {
        FName id;
        if (!find_name(n, id)) return nullptr;
        each_object([&](UObject* o) {
            if (o->name == id && is_class_object(o)) {
                r = o;
                return false;
            }
            return true;
        });
    }
    if (!r || !is_class_object(r)) return nullptr;
    c = handle(r);
    return (UClass*)r;
}
bool FuncSpec::parse(std::string_view s) {
    s = util::trim(s);
    size_t c = s.find_last_of(".:");
    if (c == s.npos || c == 0 || c + 1 >= s.size()) return false;
    text = s;
    func = s.substr(c + 1);
    full = s[0] == '/';
    cls = s.substr(0, c);
    size_t k = cls.find_last_of("./");
    if (k != cls.npos) cls = cls.substr(k + 1);
    return !cls.empty() && find_name(func, id) && find_name(cls, cls_id);
}
bool FuncSpec::match(const UFunction* f) const {
    return f->name == id && f->outer && f->outer->name == cls_id &&
           (!full || _stricmp(path(f).c_str(), text.c_str()) == 0);
}
static UClass* fn_class;
UFunction* find_function(const FuncSpec& s) {
    UFunction* r = nullptr;
    each_object([&](UObject* o) {
        if (o->cls == fn_class && s.match((UFunction*)o)) {
            r = (UFunction*)o;
            return false;
        }
        return true;
    });
    return r;
}
UFunction* find_function(UObject* o, std::string_view n) {
    FName id;
    if (!find_name(n, id)) return nullptr;
    for (UStruct* c = o->cls; c; c = c->super)
        for (UField* f = c->children; f; f = f->next)
            if (f->name == id && f->cls == fn_class) return (UFunction*)f;
    return nullptr;
}
FProperty* find_prop(const UStruct* s, std::string_view n) {
    FName id;
    if (!find_name(n, id)) return nullptr;
    for (; s; s = s->super)
        for (FProperty* p = s->props; p; p = (FProperty*)p->next)
            if (p->name == id) return p;
    return nullptr;
}
std::string prop_type(const FProperty* p) { return str(p->cls->name); }

// ---------------------------------------------------------------- values
// Plain types have no init/copy virtuals (the engine checks the flags first), so the flag tests are required.
void prop_init(FProperty* p, void* v) {
    if (p->pflags & CPF_ZeroCtor)
        memset(v, 0, (size_t)p->elem_size * p->array_dim);
    else
        ((void (*)(FProperty*, void*))p->vt[PV_Init])(p, v);
}
void prop_destroy(FProperty* p, void* v) {
    if (!(p->pflags & (CPF_Pod | CPF_NoDtor))) ((void (*)(FProperty*, void*))p->vt[PV_Destroy])(p, v);
}
void prop_copy(FProperty* p, void* d, const void* s) {
    if (p->pflags & CPF_Pod)
        memcpy(d, s, (size_t)p->elem_size * p->array_dim);
    else
        ((void (*)(FProperty*, void*, const void*, int32_t))p->vt[PV_Copy])(p, d, s, p->array_dim);
}
void process_event(UObject* o, UFunction* f, void* p) {
    ((void (*)(UObject*, UFunction*, void*))o->vt[VT_ProcessEvent])(o, f, p);
}

static std::string take(FString& s) {
    std::string r = s.data && s.num > 1 ? util::narrow({s.data, (size_t)s.num - 1}) : std::string();
    if (str_prop) prop_destroy(str_prop, &s);
    s = {};
    return r;
}
// A text as the player sees it. The engine's own notation has the source text, or only the place in a table.
static bool shown_text(const void* v, std::string& out) {
    static bool busy; // somebody hooks the very function that is asked here
    if (!t2s || busy) return false;
    struct {
        uint64_t in[2]; // an FText. The function only looks at it
        FString ret;
    } p{};
    memcpy(p.in, v, sizeof p.in);
    busy = true;
    process_event(t2s_obj, t2s, &p);
    busy = false;
    out = take(p.ret);
    return true;
}
std::string text_get(FProperty* p, const void* v) {
    std::string t = prop_type(p);
    if (std::string s; t == "TextProperty" && shown_text(v, s)) return s;
    if (t == "StrProperty") {
        auto s = (const FString*)v;
        return s->data && s->num > 1 ? util::narrow({s->data, (size_t)s->num - 1}) : std::string();
    }
    if (t == "NameProperty") return str(*(const FName*)v);
    if (t == "ObjectProperty" || t == "ClassProperty") return path(*(UObject* const*)v);
    FString out{};
    ((void (*)(FProperty*, FString&, const void*, int, const void*, UObject*, int32_t, UObject*))p->vt[PV_Export])(
        p, out, v, 0, nullptr, nullptr, 0, nullptr);
    return take(out);
}
bool text_set(FProperty* p, void* v, std::string_view s) {
    std::wstring w = util::widen(s);
    std::string t = prop_type(p);
    if (t == "StrProperty") {
        FString f{w.data(), w.empty() ? 0 : (int)w.size() + 1, w.empty() ? 0 : (int)w.size() + 1};
        prop_copy(p, v, &f);
        return true;
    }
    if (t == "NameProperty") {
        FName n;
        if (!find_name(s, n)) return false;
        *(FName*)v = n;
        return true;
    }
    if (t == "TextProperty") {
        std::wstring q = L"INVTEXT(\"";
        for (wchar_t c : w) {
            if (c == L'"' || c == L'\\') q += L'\\';
            if (c == L'\n')
                q += L"\\n";
            else
                q += c;
        }
        w = q + L"\")";
    }
    // an FOutputDevice that ignores errors
    static void* sink_vt[32];
    static struct {
        void** vt;
        uint64_t pad[8];
    } sink{sink_vt, {}};
    for (auto& e : sink_vt) e = (void*)+[]() -> void* { return nullptr; };
    return ((const wchar_t* (*)(FProperty*, const wchar_t*, void*, int, UObject*, int32_t, void*))p->vt[PV_Import])(
               p, w.c_str(), v, 0, nullptr, 0, &sink) != nullptr;
}

// ---------------------------------------------------------------- startup checks
static bool has_bytes(const void* fn, size_t n, const std::vector<int>& pat) {
    auto b = (const uint8_t*)fn;
    for (size_t i = 0; i + pat.size() <= n; ++i) {
        size_t k = 0;
        while (k < pat.size() && (pat[k] < 0 || pat[k] == b[i + k])) ++k;
        if (k == pat.size()) return true;
    }
    return false;
}
static UFunction* add_int;
static UObject* math_cdo;
UObject* game_engine() {
    UObject* r = nullptr;
    each_object([&](UObject* o) {
        if (!o->cls || (o->flags & (RF_CDO | RF_Archetype | RF_NotReady))) return true;
        for (UStruct* c = o->cls; c; c = c->super)
            if (str(c->name) == "GameEngine") {
                r = o;
                return false;
            }
        return true;
    });
    return r;
}
bool verify(std::string& why) {
    UClass *math = nullptr, *kstr = nullptr, *object = nullptr, *ktext = nullptr;
    UFunction* script = nullptr;
    add_int = s2n = t2s = nullptr;
    each_object([&](UObject* o) {
        if (!o->cls) return true;
        std::string c = str(o->cls->name), n;
        if (c == "Class") {
            n = str(o->name);
            if (n == "KismetMathLibrary")
                math = (UClass*)o;
            else if (n == "KismetStringLibrary")
                kstr = (UClass*)o;
            else if (n == "KismetTextLibrary")
                ktext = (UClass*)o;
            else if (n == "Object")
                object = (UClass*)o;
        } else if (c == "Function") {
            auto f = (UFunction*)o;
            fn_class = o->cls;
            n = str(o->name);
            if (n == "Add_IntInt")
                add_int = f;
            else if (n == "Conv_StringToName")
                s2n = f;
            else if (n == "Conv_TextToString")
                t2s = f;
            if (!(f->fflags & FUNC_Native) && f->func && !script) script = f;
        }
        return true;
    });
    if (!math || !kstr || !object || !add_int || !s2n) {
        why = "core classes not loaded yet";
        return false;
    }
    math_cdo = math->cdo;
    s2n_obj = kstr->cdo;
    if (!math_cdo || !s2n_obj || !object->cdo) {
        why = "class defaults not created yet";
        return false;
    }
    auto shape = [](UFunction* f, int size, int ret, std::initializer_list<std::pair<const char*, int>> ps) {
        FProperty* p = f->props;
        for (auto& [t, off] : ps) {
            if (!p || prop_type(p) != t || p->offset != off || !(p->pflags & CPF_Parm)) return false;
            p = (FProperty*)p->next;
        }
        return !p && f->parms_size == size && f->ret_offset == ret && (f->fflags & FUNC_Native) &&
               in_text((void*)f->func);
    };
    if (!shape(add_int, 12, 8, {{"IntProperty", 0}, {"IntProperty", 4}, {"IntProperty", 8}}) ||
        !shape(s2n, 24, 16, {{"StrProperty", 0}, {"NameProperty", 16}})) {
        why = "MISMATCH: function/property layout";
        return false;
    }
    str_prop = s2n->props;
    t2s_obj = ktext ? ktext->cdo : nullptr;
    if (!t2s || !t2s_obj || !shape(t2s, 32, 16, {{"TextProperty", 0}, {"StrProperty", 16}})) t2s = nullptr;
    void* pe = object->cdo->vt[VT_ProcessEvent];
    if (!in_text(pe) || !has_bytes(pe, 0x200, {0xF7, -1, 0xB0, 0, 0, 0, 0, 4, 0, 0})) {
        why = "MISMATCH: ProcessEvent slot";
        return false;
    }
    if (script && !has_bytes((void*)script->func, 0x60, {0xFF, -1, 0x58, 0x02, 0, 0})) {
        why = "MISMATCH: script interpreter / callspace slot";
        return false;
    }
    return true;
}
bool in_code(const void* p) { return in_text(p); }
// Values through the engine's own import, export, copy and destroy: the numbers of those virtual functions are the
// likeliest thing to move in an engine update, and a wrong one would call something else entirely.
static bool values_work() {
    for (int i : {(int)PV_Export, (int)PV_Import, (int)PV_Copy, (int)PV_Destroy, (int)PV_Init})
        if (!in_text(add_int->props->vt[i]) || !in_text(str_prop->vt[i])) return false;
    int n = 0, m = 0;
    if (!text_set(add_int->props, &n, "-1234") || n != -1234 || text_get(add_int->props, &n) != "-1234") return false;
    ((void (*)(FProperty*, void*, const void*, int32_t))add_int->props->vt[PV_Copy])(add_int->props, &m, &n, 1);
    if (m != -1234) return false;
    FString a{}, b{};
    if (!text_set(str_prop, &a, "Keel \xC3\xA9")) return false;
    prop_copy(str_prop, &b, &a);
    bool ok = b.data && b.data != a.data && text_get(str_prop, &b) == "Keel \xC3\xA9";
    prop_destroy(str_prop, &a), prop_destroy(str_prop, &b);
    return ok;
}
bool self_test(std::string& why) {
    struct {
        int a, b, r;
    } p{40, 2, 0};
    process_event(math_cdo, add_int, &p);
    if (p.r != 42) {
        why = "ProcessEvent returned a wrong result";
        return false;
    }
    FName n;
    if (!find_name("KismetMathLibrary", n) || !(n == ((UObject*)add_int->outer)->name)) {
        why = "name conversion mismatch";
        return false;
    }
    if (!values_work()) {
        why = "values cannot be read and written as expected";
        return false;
    }
    return true;
}
} // namespace ue
