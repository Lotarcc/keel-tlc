// The function table mods get: keel_api.h, filled in.
#include "hooks.h"
#include "internal.h"
#include "keel/version.h"
#include "util.h"
#include <malloc.h>
#include <filesystem>

using namespace ue;
namespace host {
bool is_param(const FProperty* p) { return p && (p->pflags & CPF_Parm); }
static FProperty* param(FrameImpl* f, int idx, const char* name, void** a) {
    int k = 0;
    FName id;
    *a = nullptr;
    if (!f || (name && !find_name(name, id))) return nullptr;
    if (!alive(f->function)) return nullptr;
    for (FProperty* p = f->f->props; is_param(p); p = (FProperty*)p->next) {
        bool ret = p->pflags & CPF_Return;
        if (name ? p->name == id : idx == -1 ? ret : !ret && k++ == idx) {
            *a = f->mem + p->offset;
            return p;
        }
    }
    return nullptr;
}
static UObject* ob(const KeelObj& h) { return alive(h) ? (UObject*)h.ptr : nullptr; }
// The function's name goes into the message, so that an author finds the call.
#define GAME(name, r)                                                                                                  \
    if (!on_game(nullptr, "keel api " name)) return r
static const char* type_name(FProperty* p) {
    static std::map<uint32_t, std::string> c;
    auto& s = c[p->cls->name.id];
    if (s.empty()) s = prop_type(p);
    return s.c_str();
}
static bool instance_of(UObject* o, FName n) {
    return o->cls && !(o->flags & (RF_CDO | RF_Archetype | RF_NotReady)) && is_a(o->cls, n);
}

std::string full_type(FProperty* p) { // adds the struct, class or element type
    std::string t = prop_type(p);
    auto nm = [](void* o) { return o ? str(((UObject*)o)->name) : std::string("?"); };
    if (t == "StructProperty" || t == "ObjectProperty" || t == "SoftObjectProperty" || t == "ByteProperty")
        return p->sub0 ? t + "<" + nm(p->sub0) + ">" : t;
    if (t == "ClassProperty" || t == "SoftClassProperty") return t + "<" + nm(p->sub1) + ">";
    if (t == "EnumProperty") return t + "<" + nm(p->sub1) + ">";
    if (t == "ArrayProperty") return t + "<" + full_type((FProperty*)p->sub1) + ">";
    if (t == "MapProperty")
        return t + "<" + full_type((FProperty*)p->sub0) + ", " + full_type((FProperty*)p->sub1) + ">";
    return t;
}

const KeelApi* api() {
    static const KeelApi t = [] {
        KeelApi a{};
        a.size = sizeof a;
        a.version = KEEL_API_VERSION;
        a.log = [](KeelMod* m, int l, const char* s) {
            if (!m || !s) return;
            if (l == KEEL_LOG_ERROR && GetCurrentThreadId() == game_thread) m->last_error = s;
            if (uint64_t t = GetTickCount64() / 1000; t != m->log_second) m->log_second = t, m->log_count = 0;
            if (++m->log_count <= 50)
                util::log(m->name, l, s);
            else if (m->log_count == 51)
                util::log(m->name, KEEL_LOG_WARN, "writes too much into the log; the rest of this second is left out");
        };
        a.post = [](KeelMod* m, KeelEventFn f, void* u) {
            if (m && f) post(m, f, u);
        };
        a.error = [](KeelMod* m, const char* s) {
            util::log(m->name, KEEL_LOG_ERROR, s ? s : "");
            m->last_error = s ? s : "";
            uint64_t t = GetTickCount64();
            m->errors.push_back(t);
            while (!m->errors.empty() && t - m->errors.front() > 30000) m->errors.pop_front();
            if (m->errors.size() >= 10 && m->active) {
                m->active = false;
                m->cleanup = true;
                m->problem = std::string("suspended after 10 errors in 30 s; last: ") + (s ? s : "");
                log(KEEL_LOG_WARN, m->name + " " + m->problem);
            }
        };
        a.mod_dir = [](KeelMod* m) { return m->dir_utf8.c_str(); };
        a.config = [](KeelMod* m, const char* k, char* o, int c) {
            auto i = m->cfg.find(k);
            return i == m->cfg.end() ? -1 : util::copy_out(i->second, o, c);
        };
        a.state_set = [](KeelMod* m, const char* k, const char* v) { m->state[k] = v; };
        a.state_get = [](KeelMod* m, const char* k, char* o, int c) {
            auto i = m->state.find(k);
            return i == m->state.end() ? -1 : util::copy_out(i->second, o, c);
        };
        a.on_tick = [](KeelMod* m, KeelTickFn f, void* u) { return subscribe(m, Tick, (void*)f, u); };
        a.on_world = [](KeelMod* m, KeelWorldFn f, void* u) { return subscribe(m, World, (void*)f, u); };
        a.on_config = [](KeelMod* m, KeelEventFn f, void* u) { return subscribe(m, Config, (void*)f, u); };
        a.on_key = [](KeelMod* m, int vk, int mods, KeelEventFn f, void* u) {
            Sub s{};
            s.vk = vk;
            s.modifiers = mods;
            return subscribe(m, Key, (void*)f, u, std::move(s));
        };
        a.after = [](KeelMod* m, float sec, KeelEventFn f, void* u) {
            Sub s{};
            s.due = now_s + sec;
            return subscribe(m, Timer, (void*)f, u, std::move(s));
        };
        a.command = [](KeelMod* m, const char* n, const char* h, KeelCommandFn f, void* u) {
            Sub s{};
            s.name = n;
            s.help = h ? h : "";
            return subscribe(m, Command, (void*)f, u, std::move(s));
        };
        a.hook = [](KeelMod* m, const char* fn, KeelHookFn pre, KeelHookFn post, void* u, int fl) -> uint64_t {
            GAME("hook", 0);
            FuncSpec s;
            if (!m || (!pre && !post) || !fn || !s.parse(fn)) {
                util::log(m ? m->name : "?", KEEL_LOG_ERROR,
                    std::string("bad hook target '") + (fn ? fn : "") + "', expected Class.Function");
                return 0;
            }
            uint64_t id = next_id++;
            hooks::add({id, m, pre, post, u, m->info.priority}, s, fl);
            return id;
        };
        a.remove = [](KeelMod* m, uint64_t id) {
            GAME("remove", );
            hooks::remove(id);
            for (auto& s : subs)
                if (s->id == id && s->mod == m) s->dead = true;
        };
        a.find_pattern = [](const char* s) -> void* {
            auto p = util::parse_pattern(s ? s : "");
            if (p.empty()) return nullptr;
            auto mod = (uint8_t*)GetModuleHandleW(nullptr);
            auto nt = (IMAGE_NT_HEADERS*)(mod + ((IMAGE_DOS_HEADER*)mod)->e_lfanew);
            auto sec = IMAGE_FIRST_SECTION(nt);
            // first section is .text
            size_t k = 0;
            while (p[k] < 0) ++k;
            uint8_t* hit = nullptr;
            const uint8_t *b = mod + sec->VirtualAddress, *e = b + sec->Misc.VirtualSize - p.size();
            for (const uint8_t* c = b; c < e; ++c) {
                c = (const uint8_t*)memchr(c + k, p[k], e - c);
                if (!c) break;
                c -= k;
                size_t i = 0;
                while (i < p.size() && (p[i] < 0 || p[i] == c[i])) ++i;
                if (i == p.size()) {
                    if (hit) return nullptr;
                    hit = (uint8_t*)c;
                }
            }
            return hit;
        };
        a.detour = [](KeelMod* m, void* t, void* r, void** o) {
            GAME("detour", 0);
            std::string why;
            m->detoured = true;
            if (hooks::detour(m, t, r, o, why)) return 1;
            util::log(m->name, KEEL_LOG_ERROR, "detour failed: " + why);
            return 0;
        };
        a.alive = [](KeelObj h) {
            GAME("alive", 0);
            return (int)alive(h);
        };
        a.find = [](const char* p) {
            GAME("find", KeelObj{});
            return handle(find_object(p));
        };
        a.find_first = [](const char* c) {
            KeelObj r{};
            GAME("find_first", r);
            FName n;
            if (find_name(c, n))
                each_object([&](UObject* o) {
                    if (instance_of(o, n)) {
                        r = handle(o);
                        return false;
                    }
                    return true;
                });
            return r;
        };
        a.find_all = [](const char* c, KeelObj* out, int cap) {
            GAME("find_all", 0);
            int k = 0;
            FName n;
            if (find_name(c, n))
                each_object([&](UObject* o) {
                    if (instance_of(o, n)) {
                        if (k < cap) out[k] = handle(o);
                        ++k;
                    }
                    return true;
                });
            return k;
        };
        a.wrap = [](void* p) { return handle((UObject*)p); };
        a.class_of = [](KeelObj h) {
            GAME("class_of", KeelObj{});
            auto o = ob(h);
            return o ? handle(o->cls) : KeelObj{};
        };
        a.outer_of = [](KeelObj h) {
            GAME("outer_of", KeelObj{});
            auto o = ob(h);
            return o ? handle(o->outer) : KeelObj{};
        };
        a.class_default = [](const char* c) {
            GAME("class_default", KeelObj{});
            auto k = find_class(c);
            return k ? handle(k->cdo) : KeelObj{};
        };
        a.is_a = [](KeelObj h, const char* c) {
            GAME("is_a", 0);
            auto o = ob(h);
            FName n;
            return o && find_name(c, n) && is_a(o->cls, n) ? 1 : 0;
        };
        a.obj_name = [](KeelObj h, char* o, int c) {
            GAME("obj_name", -1);
            auto x = ob(h);
            return x ? util::copy_out(str(x->name), o, c) : -1;
        };
        a.obj_path = [](KeelObj h, char* o, int c) {
            GAME("obj_path", -1);
            auto x = ob(h);
            return x ? util::copy_out(path(x), o, c) : -1;
        };
        a.world = [] { return cur_world; };
        a.prop = [](KeelObj h, const char* n, void** a) -> KeelProp* {
            *a = nullptr;
            GAME("prop", nullptr);
            auto o = ob(h);
            auto p = o ? find_prop(o->cls, n) : nullptr;
            if (p) *a = (uint8_t*)o + p->offset + (prop_type(p) == "BoolProperty" ? p->b.byte_offset : 0);
            return (KeelProp*)p;
        };
        a.prop_info = [](KeelProp* k, KeelPropInfo* i) {
            GAME("prop_info", 0);
            auto p = (FProperty*)k;
            if (!p) return 0;
            *i = {type_name(p), p->offset, p->elem_size, p->array_dim, 0, (p->pflags & CPF_Parm) != 0,
                (p->pflags & CPF_Out) != 0, (p->pflags & CPF_Return) != 0, p->pflags};
            if (!strcmp(i->type, "BoolProperty")) i->bool_mask = p->b.field_mask;
            return 1;
        };
        a.prop_name = [](KeelProp* k, char* o, int c) {
            return k ? util::copy_out(str(((FProperty*)k)->name), o, c) : -1;
        };
        // For bools the address already points at the byte, and the engine's text code adds the byte offset itself.
        a.text_get = [](KeelProp* k, const void* v, char* o, int c) {
            GAME("text_get", -1);
            auto p = (FProperty*)k;
            if (!p || !v) return -1;
            if (prop_type(p) == "BoolProperty")
                return util::copy_out(*(uint8_t*)v & p->b.field_mask ? "True" : "False", o, c);
            return util::copy_out(text_get(p, v), o, c);
        };
        a.text_set = [](KeelProp* k, void* v, const char* s) {
            GAME("text_set", 0);
            auto p = (FProperty*)k;
            if (!p || !v || !s) return 0;
            if (prop_type(p) == "BoolProperty") {
                bool on = !_stricmp(s, "true") || !strcmp(s, "1");
                if (!on && _stricmp(s, "false") && strcmp(s, "0")) return 0;
                auto b = (uint8_t*)v;
                *b = on ? (*b & ~p->b.field_mask) | p->b.byte_mask : *b & ~p->b.field_mask;
                return 1;
            }
            return (int)text_set(p, v, s);
        };
        a.array = [](KeelProp* k, const void* v, void** d, int* n, KeelProp** in) {
            GAME("array", 0);
            auto p = (FProperty*)k;
            if (!p || !v || prop_type(p) != "ArrayProperty") return 0;
            auto t = (const TArray<uint8_t>*)v;
            *d = t->data;
            *n = t->num;
            *in = (KeelProp*)p->sub1;
            return 1;
        };
        a.call_begin = [](KeelObj h, const char* n) -> KeelFrame* {
            GAME("call_begin", nullptr);
            auto o = ob(h);
            auto f = o ? find_function(o, n) : nullptr;
            if (!f) return nullptr;
            size_t al = f->align > 16 ? f->align : 16;
            auto mem = (uint8_t*)_aligned_malloc(f->parms_size + al, al);
            if (!mem) return nullptr;
            memset(mem, 0, f->parms_size + al);
            for (auto p = f->props; is_param(p); p = (FProperty*)p->next) prop_init(p, mem + p->offset);
            return (KeelFrame*)new FrameImpl{h, handle(f), f, mem};
        };
        a.call_param = [](KeelFrame* f, int i, void** a) { return (KeelProp*)param((FrameImpl*)f, i, nullptr, a); };
        a.call_param_named = [](KeelFrame* f, const char* n, void** a) {
            return (KeelProp*)param((FrameImpl*)f, 0, n, a);
        };
        a.call_invoke = [](KeelFrame* k) {
            GAME("call_invoke", 0);
            auto f = (FrameImpl*)k;
            if (!f || !alive(f->object) || !alive(f->function)) return 0; // kept by a mod, and gone meanwhile
            process_event((UObject*)f->object.ptr, f->f, f->mem);
            return 1;
        };
        a.call_end = [](KeelFrame* k) {
            auto f = (FrameImpl*)k;
            if (!f) return;
            if (alive(f->function)) // else what the values hold is lost: a small leak instead of a crash
                for (auto p = f->f->props; is_param(p); p = (FProperty*)p->next) prop_destroy(p, f->mem + p->offset);
            _aligned_free(f->mem);
            delete f;
        };
        a.hook_arg = [](KeelCall* c, int i, void** a) { return (KeelProp*)hooks::arg(c, i, {}, a); };
        a.hook_arg_named = [](KeelCall* c, const char* n, void** a) { return (KeelProp*)hooks::arg(c, 0, n, a); };
        a.keep = [](KeelMod* m, KeelObj h) {
            GAME("keep", 0);
            return ob(h) ? (int)keep(m, h) : 0;
        };
        a.release = [](KeelMod* m, KeelObj h) {
            GAME("release", );
            release(m, &h);
        };
        a.keel_version = [] { return KEEL_VERSION; };
        a.game_build = [] {
            static std::string s;
            s = game_build();
            return s.c_str();
        };
        a.on_game_thread = [] { return (int)(GetCurrentThreadId() == game_thread); };
        a.config_set = [](KeelMod* m, const char* k, const char* v) {
            GAME("config_set", 0);
            auto why = set_setting(*m, k ? k : "", v ? v : "");
            if (!why.empty()) util::log(m->name, KEEL_LOG_ERROR, "setting " + std::string(k ? k : "") + ": " + why);
            return (int)why.empty();
        };
        a.data_dir = [](KeelMod* m) {
            if (m->data_utf8.empty()) {
                auto d = root + L"\\data\\" + util::widen(m->name);
                std::error_code ec;
                std::filesystem::create_directories(d, ec);
                m->data_utf8 = util::narrow(d);
            }
            return m->data_utf8.c_str();
        };
        a.notify = [](KeelMod* m, const char* s, float t) {
            GAME("notify", );
            if (s) notify(m->info.name, s, t);
        };
        a.on_save = [](KeelMod* m, int stage, KeelEventFn f, void* u) {
            Sub s{};
            s.stage = stage;
            return subscribe(m, Save, (void*)f, u, std::move(s));
        };
        a.own = [](KeelMod* m, KeelObj h) {
            GAME("own", 0);
            if (!ob(h)) return 0;
            own(m, h);
            return 1;
        };
        a.disown = [](KeelMod* m, KeelObj h) {
            GAME("disown", 0);
            return (int)disown(m, h);
        };
        a.mod_version = [](const char* id, char* o, int c) {
            GAME("mod_version", -1);
            auto m = id ? find_mod(id) : nullptr;
            return m && running(*m) ? util::copy_out(m->info.version, o, c) : -1;
        };
        a.provide = [](KeelMod* m, const char* n, int version, const void* table) {
            GAME("provide", 0);
            if (!n || !table) return 0;
            auto [i, fresh] = shared.try_emplace(n, Shared{m, version, table});
            if (!fresh && i->second.mod != m) return 0;
            i->second = {m, version, table};
            return 1;
        };
        a.request = [](const char* n, int least) -> const void* {
            GAME("request", nullptr);
            auto i = n ? shared.find(n) : shared.end();
            return i != shared.end() && i->second.mod->active && i->second.version >= least ? i->second.table : nullptr;
        };
        a.field = [](KeelProp* k, void* v, const char* n, void** out) -> KeelProp* {
            *out = nullptr;
            GAME("field", nullptr);
            auto p = (FProperty*)k;
            if (!p || !v || prop_type(p) != "StructProperty" || !p->sub0) return nullptr;
            auto f = find_prop((UStruct*)p->sub0, n);
            if (f) *out = (uint8_t*)v + f->offset + (prop_type(f) == "BoolProperty" ? f->b.byte_offset : 0);
            return (KeelProp*)f;
        };
        a.member_name = [](KeelProp* k, int i, char* o, int c) {
            GAME("member_name", -1);
            auto p = (FProperty*)k;
            if (!p || i < 0 || prop_type(p) != "StructProperty" || !p->sub0) return -1;
            for (auto s = (UStruct*)p->sub0; s; s = s->super)
                for (auto f = s->props; f; f = (FProperty*)f->next)
                    if (!i--) return util::copy_out(str(f->name), o, c);
            return -1;
        };
        a.type_text = [](KeelProp* k, char* o, int c) {
            GAME("type_text", -1);
            return k ? util::copy_out(full_type((FProperty*)k), o, c) : -1;
        };
        a.accepts = [](KeelProp* k, KeelObj h) {
            GAME("accepts", 0);
            auto p = (FProperty*)k;
            auto o = ob(h);
            if (!p || !o) return 0;
            auto t = prop_type(p);
            if (t == "ClassProperty") { // sub1: the class it must come from
                FName cls;
                if (!find_name("Class", cls) || !is_a(o->cls, cls)) return 0;
                return (int)(!p->sub1 || is_a((UStruct*)o, ((UObject*)p->sub1)->name));
            }
            return (int)(t != "ObjectProperty" || !p->sub0 || is_a(o->cls, ((UObject*)p->sub0)->name));
        };
        return a;
    }();
    return &t;
}
} // namespace host
