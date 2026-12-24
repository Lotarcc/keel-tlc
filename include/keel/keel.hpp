// SPDX-License-Identifier: MIT-0
// Keel for C++ mods. Header only.
//
//   #include <keel/keel.hpp>
//   KEEL_MOD {
//       keel::log("hello");
//       keel::hook("BP_Foo_C.TakeDamage", [](keel::Call& c) { c.set("Amount", 0.0); });
//   }
//
// Mistakes such as a misspelled property or a wrong type throw keel::Error. Inside a callback that is logged
// against your mod and the callback ends; the game is not affected.
#pragma once
#if !(defined(_MSVC_LANG) ? _MSVC_LANG >= 202002L : __cplusplus >= 202002L)
#error "Keel mods need C++20: add /std:c++20 (or -std=c++20)"
#endif
#if !defined(_M_X64) && !defined(__x86_64__)
#error "Keel mods are 64-bit: build for x64"
#endif
#if defined(_MSC_VER) && !defined(_CPPUNWIND)
#error "Keel reports mistakes as C++ exceptions: add /EHsc"
#endif
#include "keel_api.h"
#include "version.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace keel {
inline const KeelApi* api;
inline KeelMod* self;
struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct Vector2 {
    double x = 0, y = 0;
}; // FVector2D
struct Vector {
    double x = 0, y = 0, z = 0;
}; // FVector
struct Rotator {
    double pitch = 0, yaw = 0, roll = 0;
};
struct Color {
    float r = 1, g = 1, b = 1, a = 1;
}; // FLinearColor
// FTransform
struct Transform {
    double quat[4]{0, 0, 0, 1};
    Vector pos;
    double pad1 = 0;
    Vector scale{1, 1, 1};
    double pad2 = 0;
    Transform() = default;
    Transform(Vector p, double yaw = 0, Vector s = {1, 1, 1}) : pos(p), scale(s) {
        double h = yaw * 3.14159265358979323846 / 360;
        quat[2] = std::sin(h);
        quat[3] = std::cos(h);
    }
};

inline void log(const std::string& s) { api->log(self, KEEL_LOG_INFO, s.c_str()); }
inline void warn(const std::string& s) { api->log(self, KEEL_LOG_WARN, s.c_str()); }

class Object;
namespace detail {
template <class F> std::string text(F f) {
    std::string s(256, 0);
    int n = f(s.data(), (int)s.size());
    if (n < 0) return {};
    if (n >= (int)s.size()) {
        s.resize(n + 1);
        n = f(s.data(), (int)s.size());
    }
    s.resize(n < 0 ? 0 : n);
    return s;
}
template <class T> struct is_vec : std::false_type {};
template <class T> struct is_vec<std::vector<T>> : std::true_type {
    using item = T;
};
inline bool has(std::string_view t, std::string_view p) { return t.starts_with(p); }

template <class T> bool fits(const KeelPropInfo& i) {
    std::string_view t = i.type;
    if constexpr (std::is_same_v<T, bool>)
        return t == "BoolProperty";
    else if constexpr (std::is_same_v<T, float>)
        return t == "FloatProperty";
    else if constexpr (std::is_same_v<T, double>)
        return t == "DoubleProperty" || t == "FloatProperty"; // converted
    else if constexpr (std::is_enum_v<T> || std::is_integral_v<T>)
        return i.size == sizeof(T) && (has(t, "Int") || has(t, "UInt") || t == "ByteProperty" || t == "EnumProperty") &&
               t != "InterfaceProperty";
    else if constexpr (std::is_same_v<T, Object>)
        return t == "ObjectProperty" || t == "ClassProperty";
    else if constexpr (std::is_trivially_copyable_v<T>)
        return t == "StructProperty" && i.size == sizeof(T);
    else
        return false;
}
[[noreturn]] inline void mismatch(KeelProp* p, const KeelPropInfo& i) {
    throw Error("'" + text([&](char* o, int c) { return api->prop_name(p, o, c); }) + "' is a " +
                text([&](char* o, int c) { return api->type_text(p, o, c); }) + " of " + std::to_string(i.size) +
                " bytes, which does not match the C++ type used");
}
// "OutHit.ImpactNormal": first finds "OutHit", then walks into the struct. first(name) gives the outer value.
template <class F> std::pair<KeelProp*, void*> member(const char* path, F first) {
    std::string_view rest = path;
    auto part = [&] {
        auto w = std::string(rest.substr(0, rest.find('.')));
        rest.remove_prefix((std::min)(rest.size(), w.size() + 1));
        return w;
    };
    auto at = first(part().c_str());
    while (!rest.empty()) {
        auto w = part();
        void* a = nullptr;
        auto p = api->field(at.first, at.second, w.c_str(), &a);
        if (!p) throw Error("'" + std::string(path) + "': there is no '" + w + "' in it");
        at = {p, a};
    }
    return at;
}
template <class T> T read(KeelProp* p, const void* a);
template <class T> void write(KeelProp* p, void* a, const T& v);
} // namespace detail

class Object {
    KeelObj h{};
    std::pair<KeelProp*, void*> need(const char* path_) const {
        return detail::member(path_, [&](const char* n) {
            void* a;
            auto p = api->prop(h, n, &a);
            if (!p) {
                if (!api->on_game_thread()) throw Error("called from another thread; wrap it in keel::post");
                throw Error(api->alive(h) ? "no property '" + std::string(n) + "' on " + path()
                                          : "property '" + std::string(n) + "' used on a destroyed or empty object");
            }
            return std::pair{p, a};
        });
    }

public:
    Object() = default;
    Object(KeelObj o) : h(o) {}
    KeelObj raw() const { return h; }
    explicit operator bool() const { return api->alive(h); }
    bool operator==(const Object& o) const {
        return h.ptr == o.h.ptr && h.index == o.h.index && h.name == o.h.name && h.name_num == o.h.name_num;
    }
    std::string name() const {
        return detail::text([&](char* o, int c) { return api->obj_name(h, o, c); });
    }
    std::string path() const {
        return detail::text([&](char* o, int c) { return api->obj_path(h, o, c); });
    }
    Object cls() const { return api->class_of(h); }
    Object outer() const { return api->outer_of(h); }
    bool is_a(const char* c) const { return api->is_a(h, c); }
    bool has(const char* n) const {
        void* a;
        return api->prop(h, n, &a) != nullptr;
    }
    // T: bool, integers, enums, float, double, std::string (any type, as text), Object, std::vector<T>, or a matching
    // plain struct. "Struct.Member" reaches into structs.
    template <class T> T get(const char* n) const {
        auto [p, a] = need(n);
        return detail::read<T>(p, a);
    }
    template <class T> void set(const char* n, const T& v) const {
        auto [p, a] = need(n);
        detail::write(p, a, v);
    }
    void set(const char* n, const char* v) const { set(n, std::string(v)); }
    // Arguments are matched to the function's parameters in order.
    template <class R = void, class... A> R call(const char* fn, const A&... args) const;
};

namespace detail {
template <class T> T read(KeelProp* p, const void* a) {
    if constexpr (std::is_same_v<T, std::string>)
        return text([&](char* o, int c) { return api->text_get(p, a, o, c); });
    else if constexpr (is_vec<T>::value) {
        using I = typename is_vec<T>::item;
        void* d;
        int n;
        KeelProp* in;
        KeelPropInfo i{};
        if (!api->array(p, a, &d, &n, &in)) {
            api->prop_info(p, &i);
            mismatch(p, i);
        }
        api->prop_info(in, &i);
        T r;
        r.reserve(n);
        for (int k = 0; k < n; ++k) r.push_back(read<I>(in, (const char*)d + (size_t)k * i.size));
        return r;
    } else {
        KeelPropInfo i;
        api->prop_info(p, &i);
        if (!fits<T>(i)) mismatch(p, i);
        if constexpr (std::is_same_v<T, bool>)
            return (*(const uint8_t*)a & i.bool_mask) != 0;
        else if constexpr (std::is_same_v<T, Object>)
            return Object(api->wrap(*(void* const*)a));
        else if constexpr (std::is_same_v<T, double>)
            return i.size == 4 ? *(const float*)a : *(const double*)a;
        else
            return *(const T*)a;
    }
}
template <class T> void write(KeelProp* p, void* a, const T& v) {
    if constexpr (is_vec<T>::value) { // the engine makes an array of the right length, then the items are filled in
        using I = typename T::value_type;
        void* d;
        int n;
        KeelProp* in;
        KeelPropInfo i{};
        api->prop_info(p, &i);
        if (!api->array(p, a, &d, &n, &in)) mismatch(p, i);
        std::string s = "(";
        KeelPropInfo item{};
        api->prop_info(in, &item);
        std::string_view t = item.type;
        for (size_t k = 0; k < v.size(); ++k) { // something that fits, except for enums: only their own values do
            if (k) s += ',';
            if (t == "EnumProperty" || t == "ByteProperty") {
                if constexpr (std::is_convertible_v<I, std::string_view>)
                    s += v[k];
                else if constexpr (std::is_arithmetic_v<I> || std::is_enum_v<I>)
                    s += std::to_string((long long)v[k]);
            } else
                s += t == "StrProperty" || t == "TextProperty"       ? "\"\""
                     : t == "StructProperty" || t == "ArrayProperty" ? "()"
                     : t == "BoolProperty"                           ? "False"
                     : std::is_arithmetic_v<I>                       ? "0"
                                                                     : "None";
        }
        s += ")";
        if (!api->text_set(p, a, s.c_str()) || !api->array(p, a, &d, &n, &in) || n != (int)v.size()) mismatch(p, i);
        api->prop_info(in, &i);
        for (int k = 0; k < n; ++k) write<I>(in, (char*)d + (size_t)k * i.size, v[k]);
    } else if constexpr (std::is_convertible_v<T, std::string_view>) {
        std::string s{std::string_view(v)};
        if (!api->text_set(p, a, s.c_str())) throw Error("value '" + s + "' was not accepted");
    } else {
        KeelPropInfo i;
        api->prop_info(p, &i);
        std::string_view t = i.type;
        // numbers convert to the property's own numeric type
        if constexpr (std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
            auto put = [&](auto x) {
                using X = decltype(x);
                if constexpr (std::is_integral_v<X> && std::is_floating_point_v<T>)
                    mismatch(p, i);
                else {
                    if constexpr (std::is_integral_v<X>)
                        if ((T)(X)v != v || ((X)v < 0) != (v < 0)) mismatch(p, i);
                    *(X*)a = (X)v;
                }
            };
            if (t == "FloatProperty") return put(float{});
            if (t == "DoubleProperty") return put(double{});
            if (t == "IntProperty") return put(int32_t{});
            if (t == "Int64Property") return put(int64_t{});
            if (t == "UInt32Property") return put(uint32_t{});
            if (t == "UInt64Property") return put(uint64_t{});
            if (t == "Int16Property") return put(int16_t{});
            if (t == "UInt16Property") return put(uint16_t{});
            if (t == "Int8Property") return put(int8_t{});
            if (t == "ByteProperty" || (t == "EnumProperty" && i.size == 1)) return put(uint8_t{});
            mismatch(p, i);
        } else {
            if (!fits<T>(i)) mismatch(p, i);
            if constexpr (std::is_same_v<T, bool>)
                api->text_set(p, a, v ? "True" : "False");
            else if constexpr (std::is_same_v<T, Object>) {
                if (v.raw().ptr && !v) throw Error("the object passed was destroyed");
                if (v.raw().ptr && !api->accepts(p, v.raw()))
                    throw Error("'" + text([&](char* o, int c) { return api->prop_name(p, o, c); }) + "' takes a " +
                                text([&](char* o, int c) { return api->type_text(p, o, c); }) + ", not " + v.path());
                *(void**)a = v.raw().ptr;
            } else
                *(T*)a = v;
        }
    }
}
struct Frame {
    KeelFrame* f;
    ~Frame() { api->call_end(f); }
};
template <class F> bool safely(F&& f) {
    try {
        f();
        return true;
    } catch (const std::exception& e) { api->error(self, e.what()); } catch (...) {
        api->error(self, "an exception that is not a std::exception");
    }
    return false;
}
struct Holder {
    virtual ~Holder() = default;
};
template <class T> struct Held : Holder {
    T v;
    explicit Held(T x) : v(std::move(x)) {}
};
inline std::vector<std::unique_ptr<Holder>> kept; // callbacks live until the mod is unloaded
template <class T> T* keep(T v) {
    auto h = std::make_unique<Held<T>>(std::move(v));
    T* p = &h->v;
    kept.push_back(std::move(h));
    return p;
}
} // namespace detail

template <class R, class... A> R Object::call(const char* fn, const A&... args) const {
    detail::Frame f{api->call_begin(h, fn)};
    if (!f.f)
        throw Error(api->alive(h) ? "no function '" + std::string(fn) + "' on " + path()
                                  : "'" + std::string(fn) + "' called on a destroyed or empty object");
    int i = 0;
    auto put = [&](const auto& v) {
        void* a;
        auto p = api->call_param(f.f, i++, &a);
        if (!p) throw Error(std::string(fn) + " takes fewer arguments");
        detail::write(p, a, v);
    };
    (put(args), ...);
    if constexpr (!std::is_void_v<R>) {
        void* a;
        auto p = api->call_param(f.f, -1, &a);
        if (!p) throw Error(std::string(fn) + " returns nothing");
        api->call_invoke(f.f);
        return detail::read<R>(p, a);
    } else
        api->call_invoke(f.f);
}

// Runs f; a keel::Error in it is logged against your mod and does not go further. False if there was one.
template <class F> bool attempt(F&& f) { return detail::safely(std::forward<F>(f)); }

// A call with named parameters, for functions with many of them or with several results. Unset ones keep their zero value.
//   keel::Invoke f(mesh, "GetLocalBounds"); f.run(); auto min = f.get<keel::Vector>("Min");
class Invoke {
    std::unique_ptr<detail::Frame> f;
    std::string fn;
    std::pair<KeelProp*, void*> need(const char* path) const {
        return detail::member(path, [&](const char* n) {
            void* a;
            auto p = api->call_param_named(f->f, n, &a);
            if (!p) throw Error(fn + " has no parameter '" + n + "'");
            return std::pair{p, a};
        });
    }

public:
    Invoke(const Object& o, const char* name) : f(new detail::Frame{api->call_begin(o.raw(), name)}), fn(name) {
        if (!f->f) throw Error("cannot call '" + fn + "' on " + (o ? o.path() : "an empty object"));
    }
    template <class T> Invoke& set(const char* n, const T& v) {
        auto [p, a] = need(n);
        detail::write(p, a, v);
        return *this;
    }
    // May be repeated, also in a later frame: it throws once the object is gone.
    Invoke& run() {
        if (!api->call_invoke(f->f)) throw Error("'" + fn + "' called on an object that no longer exists");
        return *this;
    }
    template <class T> T get(const char* n = "ReturnValue") const {
        auto [p, a] = need(n);
        return detail::read<T>(p, a);
    }
};

// The function call a hook is looking at. Names are the engine's parameter names; "ReturnValue" is the result.
class Call {
    KeelCall* c;
    std::pair<KeelProp*, void*> need(const char* path) const {
        return detail::member(path, [&](const char* n) {
            void* a;
            auto p = api->hook_arg_named(c, n, &a);
            if (!p) throw Error("the hooked function has no readable parameter '" + std::string(n) + "'");
            return std::pair{p, a};
        });
    }

public:
    explicit Call(KeelCall* k) : c(k) {}
    Object self() const { return c->self; }
    void skip() { c->skip = 1; } // pre hooks only
    bool skipped() const { return c->skip != 0; }
    template <class T> T get(const char* n) const {
        auto [p, a] = need(n);
        return detail::read<T>(p, a);
    }
    template <class T> void set(const char* n, const T& v) const {
        auto [p, a] = need(n);
        detail::write(p, a, v);
    }
    template <class T> T result() const {
        void* a;
        auto p = api->hook_arg(c, -1, &a);
        if (!p) throw Error("hooked function returns nothing");
        return detail::read<T>(p, a);
    }
    template <class T> void set_result(const T& v) const {
        void* a;
        auto p = api->hook_arg(c, -1, &a);
        if (!p) throw Error("hooked function returns nothing");
        detail::write(p, a, v);
    }
};

using HookFn = std::function<void(Call&)>;
inline uint64_t hook(const char* fn, HookFn before, HookFn after = {}, int flags = 0) {
    struct P {
        HookFn a, b;
    };
    bool pre = (bool)before, post = (bool)after;
    auto p = detail::keep(P{std::move(before), std::move(after)});
    return api->hook(self, fn, pre ? +[](void* u, KeelCall* c) { detail::safely([&] { Call k(c); ((P*)u)->a(k); }); } : nullptr, post ? +[](void* u, KeelCall* c) { detail::safely([&] { Call k(c); ((P*)u)->b(k); }); } : nullptr, p, flags);
}
inline uint64_t hook_after(const char* fn, HookFn after, int flags = 0) {
    return hook(fn, {}, std::move(after), flags);
}
using Fn = std::function<void()>;
namespace detail {
inline void run(void* u) {
    safely([&] { (*(Fn*)u)(); });
}
} // namespace detail
inline uint64_t on_tick(std::function<void(float)> f) {
    using T = std::function<void(float)>;
    return api->on_tick(
        self, [](void* u, float dt) { detail::safely([&] { (*(T*)u)(dt); }); }, detail::keep(std::move(f)));
}
inline uint64_t on_world(std::function<void(Object)> f) {
    using T = std::function<void(Object)>;
    return api->on_world(
        self, [](void* u, KeelObj w) { detail::safely([&] { (*(T*)u)(Object(w)); }); }, detail::keep(std::move(f)));
}
inline uint64_t on_config(Fn f) { return api->on_config(self, detail::run, detail::keep(std::move(f))); }
inline uint64_t on_key(int vk, Fn f, int modifiers = 0) {
    return api->on_key(self, vk, modifiers, detail::run, detail::keep(std::move(f)));
}
// Timers run in game time: they wait while the game is paused. The number returned stops them: keel::remove(id).
inline uint64_t after(float seconds, Fn f) {
    return api->after(self, seconds, detail::run, detail::keep(std::move(f)));
}
inline uint64_t next_frame(Fn f) { return after(0, std::move(f)); }
inline uint64_t every(float seconds, Fn f) {
    return on_tick([seconds, left = seconds, f = std::move(f)](float dt) mutable {
        if ((left -= dt) > 0) return;
        left = (std::max)(left + seconds, 0.f);
        f();
    });
}
// any thread
inline void post(Fn f) {
    api->post(
        self,
        [](void* u) {
            std::unique_ptr<Fn> p((Fn*)u);
            detail::safely(*p);
        },
        new Fn(std::move(f)));
}
inline void command(const char* name, const char* help, std::function<std::string(std::string)> f) {
    using T = std::function<std::string(std::string)>;
    api->command(
        self, name, help,
        [](void* u, const char* a, void (*print)(void*, const char*), void* o) {
            detail::safely([&] { print(o, (*(T*)u)(a).c_str()); });
        },
        detail::keep(std::move(f)));
}
inline void remove(uint64_t id) { api->remove(self, id); }

// Around the game's saving. before_save: it was asked to. on_save_write: the last moment before it reads where the player
// is. after_save: it is done.
inline uint64_t before_save(Fn f) {
    return api->on_save(self, KEEL_SAVE_BEGIN, detail::run, detail::keep(std::move(f)));
}
inline uint64_t on_save_write(Fn f) {
    return api->on_save(self, KEEL_SAVE_WRITE, detail::run, detail::keep(std::move(f)));
}
inline uint64_t after_save(Fn f) { return api->on_save(self, KEEL_SAVE_END, detail::run, detail::keep(std::move(f))); }

namespace detail {
inline std::vector<Fn> goodbyes;
inline void exit() { // the last things first
    while (!goodbyes.empty()) {
        auto f = std::move(goodbyes.back());
        goodbyes.pop_back();
        safely(f);
    }
}
} // namespace detail
// Runs when the mod is switched off or reloaded, not when the game closes. The last one registered runs first.
inline void on_unload(Fn f) { detail::goodbyes.push_back(std::move(f)); }

inline Object find(const char* path) { return api->find(path); }
inline Object find_first(const char* cls) { return api->find_first(cls); }
inline std::vector<Object> find_all(const char* cls) {
    std::vector<KeelObj> v(256);
    int n = api->find_all(cls, v.data(), 256);
    if (n > 256) {
        v.resize(n);
        n = api->find_all(cls, v.data(), n);
    }
    v.resize(n);
    return {v.begin(), v.end()};
}
inline Object statics(const char* cls) { return api->class_default(cls); } // for calling static library functions
// until the mod unloads
inline Object keep(Object o) {
    if (o && !api->keep(self, o.raw())) throw Error("cannot keep " + o.path() + " loaded");
    return o;
}
// Destroys an actor, component or widget together with the mod, whatever ends it. Use it for everything you create.
inline Object own(Object o) {
    if (o) api->own(self, o.raw());
    return o;
}
// The opposite, for the moment your mod is reloaded or switched off: what the player has built on must not fall down.
// Give it a tag, and take it over again when your mod is back. False with a Keel older than 0.9.2.
inline bool leave_behind(Object o) { return KEEL_HAS(api, disown) && o && api->disown(self, o.raw()); }
inline bool leave_everything() { return KEEL_HAS(api, disown) && api->disown(self, KeelObj{}); }
// Loads an asset or Blueprint class by path ("/Game/Dir/Name.Name", "/Game/Dir/BP_X.BP_X_C") and keeps it loaded.
inline Object load(const std::string& path) {
    auto s = statics("KismetSystemLibrary");
    return s ? keep(s.call<Object>("LoadAsset_Blocking", path)) : Object{};
}
inline Object world() { return api->world(); }
inline Object player_controller() {
    auto w = world();
    auto g = statics("GameplayStatics");
    return w && g ? g.call<Object>("GetPlayerController", w, 0) : Object{};
}
// the class itself, by name
inline Object class_of(const char* cls) {
    auto d = statics(cls);
    return d ? d.cls() : Object{};
}
inline std::vector<Object> components(const Object& actor, const char* cls = "ActorComponent") {
    return actor.call<std::vector<Object>>("K2_GetComponentsByClass", class_of(cls));
}
inline Object spawn(const Object& cls, const Transform& at) {
    auto a = Invoke(statics("GameplayStatics"), "BeginDeferredActorSpawnFromClass")
                 .set("WorldContextObject", world())
                 .set("ActorClass", cls)
                 .set("SpawnTransform", at)
                 .set("CollisionHandlingOverride", "AlwaysSpawn")
                 .run()
                 .get<Object>();
    if (!a) throw Error("could not spawn " + cls.path());
    return Invoke(statics("GameplayStatics"), "FinishSpawningActor")
        .set("Actor", a)
        .set("SpawnTransform", at)
        .run()
        .get<Object>();
}
// Draws text and boxes over the game, in pixels. Valid only inside an on_draw callback.
struct Canvas {
    Object hud;
    int width, height;
    void text(const std::string& s, float x, float y, Color c = {}, float scale = 1) const {
        hud.call("DrawText", s, c, x, y, Object{}, scale, false);
    }
    void rect(float x, float y, float w, float h, Color c) const { hud.call("DrawRect", c, x, y, w, h); }
    // any texture or render target
    void image(const Object& picture, float x, float y, float w, float h, Color tint = {}) const {
        hud.call("DrawTexture", picture, x, y, w, h, 0.f, 0.f, 1.f, 1.f, tint, "BLEND_Opaque", 1.f, false, 0.f);
    }
};
inline uint64_t on_draw(std::function<void(const Canvas&)> f) {
    return hook("HUD.ReceiveDrawHUD",
        [f = std::move(f)](Call& c) { f(Canvas{c.self(), c.get<int>("SizeX"), c.get<int>("SizeY")}); });
}
inline Object player_pawn();
// Runs once for every world as soon as the player is in it, and right away after a hot reload. The place to set things up.
inline uint64_t on_ready(Fn f) {
    return on_tick([f = std::move(f), seen = Object{}](float) mutable {
        auto w = world();
        if (!w || w == seen || !player_pawn()) return;
        seen = w;
        f();
    });
}
inline Object player_pawn() {
    auto w = world();
    auto g = statics("GameplayStatics");
    return w && g ? g.call<Object>("GetPlayerPawn", w, 0) : Object{};
}

inline std::string config(const char* key, std::string fallback = {}) {
    char b[2];
    return api->config(self, key, b, 2) < 0
               ? fallback
               : detail::text([&](char* o, int c) { return api->config(self, key, o, c); });
}
namespace detail {
inline void odd_value(const char* key, const std::string& value, const char* wanted) { // once per value
    static std::vector<std::string> told;
    auto s = std::string(key) + " = " + value;
    if (std::find(told.begin(), told.end(), s) != told.end()) return;
    told.push_back(s);
    warn("setting " + s + " is not " + wanted + ", so the default is used");
}
} // namespace detail
inline double config_num(const char* key, double fallback) {
    auto s = config(key);
    if (s.empty()) return fallback;
    char* e;
    double v = strtod(s.c_str(), &e);
    if (!*e) return v;
    return detail::odd_value(key, s, "a number"), fallback;
}
inline bool config_bool(const char* key, bool fallback) {
    auto s = config(key);
    if (s.empty()) return fallback;
    for (auto& c : s) c = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
    if (s == "1" || s == "true" || s == "yes" || s == "on") return true;
    if (s == "0" || s == "false" || s == "no" || s == "off") return false;
    return detail::odd_value(key, s, "yes or no"), fallback;
}
// Changes one of the player's settings for good, as the settings page does.
inline void set_config(const char* key, const std::string& v) {
    if (!api->config_set(self, key, v.c_str())) throw Error("setting '" + std::string(key) + "' could not be saved");
}
inline std::string mod_dir() { return api->mod_dir(self); }   // utf-8
inline std::string data_dir() { return api->data_dir(self); } // for files of your own; an update of the mod keeps them
inline void notify(const std::string& text, float seconds = 4) { api->notify(self, text.c_str(), seconds); }

// Other mods. Is one running, and which version: empty if not.
inline std::string mod_version(const char* id) {
    char b[2];
    return api->mod_version(id, b, 2) < 0 ? std::string{}
                                          : detail::text([&](char* o, int c) { return api->mod_version(id, o, c); });
}
inline bool mod_running(const char* id) {
    char b[2];
    return api->mod_version(id, b, 2) >= 0;
}
// Offers functions to other mods: T is a plain struct of function pointers that both sides know. Grow it at its end only,
// with a higher version.
template <class T> void provide(const char* name, int version, const T* table) {
    if (!api->provide(self, name, version, table))
        throw Error("another mod already provides '" + std::string(name) + "'");
}
// Empty while nobody provides it. Ask each time instead of keeping the result: the other mod can be switched off.
template <class T> const T* request(const char* name, int min_version = 1) {
    return (const T*)api->request(name, min_version);
}

// survives hot reload
inline void remember(const char* key, const std::string& v) { api->state_set(self, key, v.c_str()); }
inline std::string recall(const char* key) {
    return detail::text([&](char* o, int c) { return api->state_get(self, key, o, c); });
}
} // namespace keel

#define KEEL_MOD                                                                                                       \
    static void keel_mod_body();                                                                                       \
    extern "C" __declspec(dllexport) uint32_t keel_mod_api() { return KEEL_API_VERSION; }                              \
    extern "C" __declspec(dllexport) void keel_mod_exit() { keel::detail::exit(); }                                    \
    extern "C" __declspec(dllexport) int keel_mod_load(const KeelApi* a, KeelMod* m) {                                 \
        keel::api = a;                                                                                                 \
        keel::self = m;                                                                                                \
        if (!KEEL_HAS(a, accepts)) return 1; /* the oldest Keel these headers work with */                             \
        try {                                                                                                          \
            keel_mod_body();                                                                                           \
            return 0;                                                                                                  \
        } catch (const std::exception& e) {                                                                            \
            a->log(m, KEEL_LOG_ERROR, e.what());                                                                       \
            return 2;                                                                                                  \
        }                                                                                                              \
    }                                                                                                                  \
    static void keel_mod_body()
// Runs before the mod is switched off or reloaded; on_unload() callbacks and own()ed objects follow by themselves.
#define KEEL_UNLOAD                                                                                                    \
    static void keel_mod_goodbye();                                                                                    \
    extern "C" __declspec(dllexport) void keel_mod_unload() { keel::attempt(keel_mod_goodbye); }                       \
    static void keel_mod_goodbye()
