// Offline tests of the SDK headers: the arithmetic against values worked out without them, and every engine call they
// make against the engine's real signatures.
#include <keel/ground.hpp>
#include <keel/input.hpp>
#include <keel/kit.hpp>
#include <keel/math.hpp>
#include <keel/model.hpp>
#include <keel/world.hpp>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
using namespace keel::math;
using keel::Object;
using keel::Rotator;
using keel::Transform;
using keel::Vector;
using Check = void (*)(const char*, bool);
namespace {
bool is(double a, double b, double e = 1e-6) { return std::abs(a - b) < e; }
bool is(Vector a, Vector b, double e = 1e-6) { return is(a.x, b.x, e) && is(a.y, b.y, e) && is(a.z, b.z, e); }
bool is(Rotator a, Rotator b) { return is(a.pitch, b.pitch) && is(a.yaw, b.yaw) && is(a.roll, b.roll); }

void test_math(Check check) {
    Vector a{1, 2, 3}, b{-4, 0.5, 9};
    auto c = a;
    c += b;
    c -= {1, 1, 1};
    check("vector sums", is(a + b, {-3, 2.5, 12}) && is(a - b, {5, 1.5, -6}) && is(-a, {-1, -2, -3}) &&
                             is(a * 2, 2 * a) && is(a / 2, {0.5, 1, 1.5}) && is(c, {-4, 1.5, 11}));
    check("dot and cross",
        is(dot(a, b), 24) && is(cross(a, b), {16.5, -21, 8.5}) && is(cross({1, 0, 0}, {0, 1, 0}), {0, 0, 1}));
    check("length", is(length({2, 3, 6}), 7) && is(distance({1, 1, 1}, {3, 4, 7}), 7) &&
                        is(normal({0, 3, 4}), {0, 0.6, 0.8}) && is(normal({}), {}));
    check("between two values", is(lerp(10, 20, 0.25), 12.5) && is(lerp(a, b, 0.5), {-1.5, 1.25, 6}) &&
                                    is(lerp(Rotator{0, 170, 0}, {10, -170, 4}, 0.5), {5, 180, 2}));
    check("gentle steps",
        is(smooth(0), 0) && is(smooth(0.25), 0.15625) && is(smooth(0.5), 0.5) && is(smooth(7), 1) && is(smooth(-1), 0));
    check("steps towards a goal", is(approach(0, 1, 0.3), 0.3) && is(approach(0.9, 1, 0.3), 1) &&
                                      is(approach(5, -5, 2), 3) && is(approach(-4.5, -5, 2), -5) &&
                                      is(approach(1, 1, 0.1), 1));
    check("angles", is(wrap_angle(190), -170) && is(wrap_angle(-190), 170) && is(wrap_angle(725), 5) &&
                        is(std::abs(wrap_angle(540)), 180) && is(wrap_angle(-30), -30));

    // what the three turns mean in the engine
    check("yaw turns forward to the right", is(rotate({1, 0, 0}, {0, 90, 0}), {0, 1, 0}));
    check("pitch lifts the nose", is(rotate({1, 0, 0}, {90, 0, 0}), {0, 0, 1}));
    check("roll lowers the right side", is(rotate({0, 1, 0}, {0, 0, 90}), {0, 0, -1}));
    // from products of plain matrices: roll first, then pitch, then yaw
    Rotator r{30, 50, 70}, q{-75, -160, 200};
    check("rotate", is(rotate(a, r), {-1.852620484, 3.242017255, -0.239000965}) &&
                        is(rotate(b, q), {7.280528911, 6.425627922, 1.719070847}));
    check("unrotate", is(unrotate(a, r), {3.383498296, -1.241845356, 1.004867849}) &&
                          is(unrotate(b, q), {-7.764751713, 3.70905265, -4.816799693}) &&
                          is(unrotate(rotate(b, r), r), b));
    check("axes",
        is(forward(r), rotate({1, 0, 0}, r)) && is(right(r), rotate({0, 1, 0}, r)) && is(up(r), rotate({0, 0, 1}, r)));
    check("look at", is(look_at({100, 200, 300}, {400, 100, 50}), {-38.32881810145588, -18.43494882292201, 0}) &&
                         is(forward(look_at({100, 200, 300}, {400, 100, 50})), normal({300, -100, -250})));

    auto t = transform({10, 20, 30}, r, {2, 3, 0.5});
    check("the engine's quaternion", is(t.quat[0], -0.412523575) && is(t.quat[1], -0.426292427) &&
                                         is(t.quat[2], 0.19984886) && is(t.quat[3], 0.779845818));
    check("transform and apply", is(apply(t, a), {10.108739139, 25.514976878, 26.561511111}));
    auto y = transform({}, {0, 35, 0});
    Transform z({}, 35);
    check("same as keel::Transform for a yaw", is(y.quat[2], z.quat[2]) && is(y.quat[3], z.quat[3]));
    check("turn about an axis",
        is(apply(turn_about({}, {1, 2, 2}, 40), {3, -1, 5}), {5.155229449, 0.020109455, 2.902275821}) &&
            is(apply(turn_about({}, {0, 0, 5}, 90), {1, 0, 0}), {0, 1, 0}) &&
            is(apply(turn_about({}, {1, 0, 0}, 90), {0, 1, 0}), {0, 0, 1}) &&
            is(apply(turn_about({7, 0, 0}, {0, 1, 0}, 90), {0, 0, 1}), {8, 0, 0}));

    // the lower end of a part that is modelled hanging down must come out at the goal, whichever way that is
    bool ends = true, whole = true;
    Vector p{100, 200, 300};
    for (Vector to : {Vector{400, 100, 50}, {100, 200, 0}, {100, 200, 900}, {-50, 200, 300}, {100, 200.001, 900}}) {
        auto s = between(p, to, 250);
        ends &= is(apply(s, {}), p) && is(apply(s, {0, 0, -250}), to, 1e-5);
        double l = 0;
        for (double k : s.quat) l += k * k;
        whole &= is(l, 1);
    }
    auto none = between(p, p);
    check("a rope from one point to another", ends && whole);
    check("a rope without a length", is(none.quat[3], 1) && none.scale.z > 0 && std::isfinite(none.scale.z));

    auto h = keel::parse_hex("#80D0200a");
    check("colours", h && is(h->r, 0.21586050011389926) && is(h->g, 0.6307571363461468) &&
                         is(h->b, 0.014443843596092545) && is(h->a, 10 / 255.0) &&
                         is(keel::hex("0a0a0a").g, 0.0030352698) && !keel::parse_hex("#12345") &&
                         !keel::parse_hex("#12345g") && !keel::parse_hex(""));
}

// ---------------------------------------------------------------- an engine that only knows signatures
// As Unreal's reference has them. out: the function writes it, ret: the result.
const std::map<std::string, std::string> SIGNATURES = {
    {"K2_GetActorLocation", "ret Vector"},
    {"K2_GetActorRotation", "ret Rotator"},
    {"K2_GetComponentLocation", "ret Vector"},
    {"K2_GetComponentRotation", "ret Rotator"},
    {"K2_SetActorLocationAndRotation",
        "Vector NewLocation, Rotator NewRotation, Bool bSweep, out Hit SweepHitResult, Bool bTeleport, ret Bool"},
    {"K2_SetWorldLocationAndRotation",
        "Vector NewLocation, Rotator NewRotation, Bool bSweep, out Hit SweepHitResult, Bool bTeleport"},
    {"K2_SetRelativeTransform", "Transform NewTransform, Bool bSweep, out Hit SweepHitResult, Bool bTeleport"},
    {"K2_TeleportTo", "Vector DestLocation, Rotator DestRotation, ret Bool"},
    {"SetMobility", "Enum NewMobility"},
    {"K2_DestroyActor", ""},
    {"K2_DestroyComponent", "Object Object"},
    {"GetOwner", "ret Object"},
    {"RemoveFromParent", ""},
    {"K2_AttachToComponent", "Object Parent, Name SocketName, Enum LocationRule, Enum RotationRule, Enum ScaleRule, "
                             "Bool bWeldSimulatedBodies, ret Bool"},
    {"AddComponentByClass", "Object Class, Bool bManualAttachment, Transform RelativeTransform, Bool bDeferredFinish, "
                            "ret Object"},
    {"BeginDeferredActorSpawnFromClass",
        "Object WorldContextObject, Object ActorClass, Transform SpawnTransform, Enum CollisionHandlingOverride, "
        "Object Owner, Enum TransformScaleMethod, ret Object"},
    {"FinishSpawningActor", "Object Actor, Transform SpawnTransform, Enum TransformScaleMethod, ret Object"},
    {"LineTraceSingle",
        "Object WorldContextObject, Vector Start, Vector End, Enum TraceChannel, Bool bTraceComplex, Objects "
        "ActorsToIgnore, Enum DrawDebugType, out Hit OutHit, Bool bIgnoreSelf, Color TraceColor, Color TraceHitColor, "
        "Float DrawTime, ret Bool"},
    {"SphereTraceSingleByProfile",
        "Object WorldContextObject, Vector Start, Vector End, Float Radius, Name ProfileName, Bool bTraceComplex, "
        "Objects ActorsToIgnore, Enum DrawDebugType, out Hit OutHit, Bool bIgnoreSelf, Color TraceColor, Color "
        "TraceHitColor, Float DrawTime, ret Bool"},
    {"BoxTraceSingle",
        "Object WorldContextObject, Vector Start, Vector End, Vector HalfSize, Rotator Orientation, Enum TraceChannel, "
        "Bool bTraceComplex, Objects ActorsToIgnore, Enum DrawDebugType, out Hit OutHit, Bool bIgnoreSelf, Color "
        "TraceColor, Color TraceHitColor, Float DrawTime, ret Bool"},
    {"SphereOverlapActors",
        "Object WorldContextObject, Vector SpherePos, Float SphereRadius, Enums ObjectTypes, Object "
        "ActorClassFilter, Objects ActorsToIgnore, out Objects OutActors, ret Bool"},
    {"BoxOverlapActorsWithOrientation",
        "Object WorldContextObject, Vector BoxPos, Vector BoxExtent, Rotator Orientation, Enums ObjectTypes, Object "
        "ActorClassFilter, Objects ActorsToIgnore, out Objects OutActors, ret Bool"},
    {"GetPlayerController", "Object WorldContextObject, Int PlayerIndex, ret Object"},
    {"GetPlayerPawn", "Object WorldContextObject, Int PlayerIndex, ret Object"},
    {"GetPlayerViewPoint", "out Vector Location, out Rotator Rotation"},
    {"SetControlRotation", "Rotator NewRotation"},
    {"GetControlRotation", "ret Rotator"},
    {"IsInputKeyDown", "Name Key, ret Bool"},
    {"WasInputKeyJustPressed", "Name Key, ret Bool"},
    {"WasInputKeyJustReleased", "Name Key, ret Bool"},
    {"GetInputMouseDelta", "out Float DeltaX, out Float DeltaY"},
    {"SetIgnoreMoveInput", "Bool bNewMoveInput"},
    {"SetIgnoreLookInput", "Bool bNewLookInput"},
    {"DisableInput", "Object PlayerController"},
    {"EnableInput", "Object PlayerController"},
    {"LoadAsset_Blocking", "Name Asset, ret Object"},
    {"CreateDynamicMaterialInstance",
        "Object WorldContextObject, Object Parent, Name OptionalName, Enum CreationFlags, ret Object"},
    {"SetScalarParameterValue", "Name ParameterName, Float Value"},
    {"SetVectorParameterValue", "Name ParameterName, Color Value"},
    {"SetTextureParameterValue", "Name ParameterName, Object Value"},
    {"PlaySoundAtLocation",
        "Object WorldContextObject, Object Sound, Vector Location, Rotator Rotation, Float VolumeMultiplier, Float "
        "PitchMultiplier, Float StartTime, Object AttenuationSettings, Object ConcurrencySettings, Object OwningActor, "
        "Object InitialParams"},
    {"PlaySound2D", "Object WorldContextObject, Object Sound, Float VolumeMultiplier, Float PitchMultiplier, Float "
                    "StartTime, Object ConcurrencySettings, Object OwningActor, Bool bIsUISound"},
    {"SpawnSoundAttached",
        "Object Sound, Object AttachToComponent, Name AttachPointName, Vector Location, Rotator Rotation, Enum "
        "LocationType, Bool bStopWhenAttachedToDestroyed, Float VolumeMultiplier, Float PitchMultiplier, Float "
        "StartTime, Object AttenuationSettings, Object ConcurrencySettings, Bool bAutoDestroy, ret Object"},
    {"Stop", ""},
    {"Play", "Float StartTime"},
    {"IsPlaying", "ret Bool"},
    {"FadeOut", "Float FadeOutDuration, Float FadeVolumeLevel, Enum FadeCurve"},
    {"SetVolumeMultiplier", "Float NewVolumeMultiplier"},
    {"SetPitchMultiplier", "Float NewPitchMultiplier"},
};
const std::set<std::string> ENUM_NAMES = {"Movable", "KeepRelative", "KeepWorld", "SnapToTarget", "AlwaysSpawn",
    "TraceTypeQuery1", "TraceTypeQuery2", "Linear"};

struct Thing {
    std::string cls, name;
    std::vector<std::string> bases;
    std::map<std::string, Thing*> refs;
    std::vector<std::string> tags;
    bool alive = true;
};
struct Slot { // a parameter, a property or a member of the hit result
    std::string kind, name, text;
    bool out = false, ret = false;
    uint8_t raw[128]{};
    std::vector<void*> list;
    std::vector<Slot> members;
    Thing* of = nullptr; // whose tags
};
struct Frame {
    Thing* on;
    std::string fn;
    std::vector<std::unique_ptr<Slot>> slots; // in order
};
struct Engine {
    std::map<std::string, std::unique_ptr<Thing>> things, classes, statics;
    std::vector<std::string> calls; // "Fn on Name (Param=value, ...)"
    std::map<std::string, std::string> settings;
    std::vector<Thing*> owned;
    std::vector<std::unique_ptr<Slot>> props;
    std::function<void(Frame&)> answer;
    int saved = 0, errors = 0;
}* E;
Thing* thing(KeelObj h) { return h.ptr && ((Thing*)h.ptr)->alive ? (Thing*)h.ptr : nullptr; }
KeelObj handle(Thing* t) { return t ? KeelObj{t, 1, 1, 0, 0} : KeelObj{}; }
Thing* make(const std::string& name, const std::string& cls, std::vector<std::string> bases = {}) {
    auto& t = E->things[name];
    t = std::make_unique<Thing>();
    t->cls = cls;
    t->name = name;
    t->bases = std::move(bases);
    return t.get();
}
Slot* slot(KeelProp* p) { return (Slot*)p; }
int copy(const std::string& s, char* o, int c) {
    if (c > 0) {
        auto n = (std::min)(s.size(), (size_t)c - 1);
        memcpy(o, s.data(), n);
        o[n] = 0;
    }
    return (int)s.size();
}
void* value(Slot& s) { return s.raw; }
std::string show(Slot& s) {
    char b[96];
    auto d = (double*)s.raw;
    if (s.kind == "Vector" || s.kind == "Rotator") return snprintf(b, sizeof b, "%g %g %g", d[0], d[1], d[2]), b;
    if (s.kind == "Transform") return snprintf(b, sizeof b, "%g %g %g", d[4], d[5], d[6]), b;
    if (s.kind == "Float") return snprintf(b, sizeof b, "%g", *(float*)s.raw), b;
    if (s.kind == "Int") return std::to_string(*(int*)s.raw);
    if (s.kind == "Bool") return *s.raw ? "true" : "false";
    if (s.kind == "Object") return *(Thing**)s.raw ? (*(Thing**)s.raw)->name : "-";
    if (s.kind == "Objects") return std::to_string(s.list.size());
    if (s.kind == "Enum" && s.text.empty()) return std::to_string(*s.raw);
    return s.text;
}
std::unique_ptr<Slot> new_slot(const std::string& kind, const std::string& name) {
    auto s = std::make_unique<Slot>();
    s->kind = kind;
    s->name = name;
    if (kind == "Hit")
        for (auto [k, n] : {std::pair{"Bool", "bBlockingHit"}, {"Bool", "bStartPenetrating"}, {"Float", "Time"},
                 {"Float", "Distance"}, {"Vector", "Location"}, {"Vector", "ImpactPoint"}, {"Vector", "Normal"},
                 {"Vector", "ImpactNormal"}, {"Weak", "Component"}})
            s->members.push_back(std::move(*new_slot(k, n)));
    return s;
}
KeelObj class_thing(const char* n) { // each class a mod may ask for exists
    auto& c = E->classes[n];
    if (!c) {
        c = std::make_unique<Thing>();
        c->cls = "Class";
        c->name = n;
    }
    return handle(c.get());
}
KeelApi table() {
    KeelApi a{};
    a.size = sizeof a;
    a.version = KEEL_API_VERSION;
    a.log = [](KeelMod*, int, const char*) {};
    a.error = [](KeelMod*, const char* s) { ++E->errors, printf("      %s\n", s); };
    a.config = [](KeelMod*, const char* k, char* o, int c) {
        auto i = E->settings.find(k);
        return i == E->settings.end() ? -1 : copy(i->second, o, c);
    };
    a.config_set = [](KeelMod*, const char* k, const char* v) { return ++E->saved, E->settings[k] = v, 1; };
    a.after = [](KeelMod*, float, KeelEventFn, void*) -> uint64_t { return 1; };
    a.on_game_thread = [] { return 1; };
    a.alive = [](KeelObj h) { return thing(h) ? 1 : 0; };
    a.find = [](const char* p) {
        for (auto& [n, t] : E->things)
            if ("/Map." + n == p) return handle(t.get());
        return KeelObj{};
    };
    a.wrap = [](void* p) { return handle((Thing*)p); };
    a.class_default = [](const char* n) {
        auto& c = E->statics[n];
        if (!c) c = std::make_unique<Thing>(), c->cls = c->name = n;
        return handle(c.get());
    };
    a.class_of = [](KeelObj h) { return thing(h) ? class_thing(thing(h)->cls.c_str()) : KeelObj{}; };
    a.world = [] { return handle(E->things["World"].get()); };
    a.is_a = [](KeelObj h, const char* c) {
        auto t = thing(h);
        return t && (t->cls == c || std::count(t->bases.begin(), t->bases.end(), c)) ? 1 : 0;
    };
    a.obj_name = a.obj_path = [](KeelObj h, char* o, int c) { return thing(h) ? copy(thing(h)->name, o, c) : -1; };
    a.keep = [](KeelMod*, KeelObj) { return 1; };
    a.own = [](KeelMod*, KeelObj h) { return E->owned.push_back(thing(h)), 1; };
    a.prop = [](KeelObj h, const char* n, void** at) -> KeelProp* {
        auto t = thing(h);
        if (t && n == std::string("Tags")) {
            auto& s = *E->props.emplace_back(new_slot("Names", n));
            s.of = t;
            for (auto& tag : t->tags) s.list.push_back(&tag);
            return *at = s.raw, (KeelProp*)&s;
        }
        if (!t || !t->refs.count(n)) return nullptr;
        E->props.push_back(new_slot("Object", n));
        *(Thing**)E->props.back()->raw = t->refs[n];
        *at = E->props.back()->raw;
        return (KeelProp*)E->props.back().get();
    };
    a.prop_name = [](KeelProp* p, char* o, int c) { return copy(slot(p)->name, o, c); };
    a.type_text = [](KeelProp* p, char* o, int c) { return copy(slot(p)->kind, o, c); };
    a.prop_info = [](KeelProp* p, KeelPropInfo* i) {
        static const std::map<std::string, std::pair<const char*, int>> types = {{"Vector", {"StructProperty", 24}},
            {"Rotator", {"StructProperty", 24}}, {"Transform", {"StructProperty", 96}},
            {"Color", {"StructProperty", 16}}, {"Float", {"FloatProperty", 4}}, {"Int", {"IntProperty", 4}},
            {"Bool", {"BoolProperty", 1}}, {"Object", {"ObjectProperty", 8}}, {"Enum", {"EnumProperty", 1}},
            {"Name", {"NameProperty", 8}}, {"Weak", {"WeakObjectProperty", 8}}, {"Objects", {"ArrayProperty", 16}},
            {"Enums", {"ArrayProperty", 16}}, {"Names", {"ArrayProperty", 16}}, {"Tag", {"NameProperty", 8}},
            {"Hit", {"StructProperty", 256}}};
        auto& t = types.at(slot(p)->kind);
        *i = {t.first, 0, t.second, 1, 1, 1, 0, 0, 0};
        return 1;
    };
    a.accepts = [](KeelProp*, KeelObj) { return 1; };
    a.field = [](KeelProp* p, void*, const char* n, void** at) -> KeelProp* {
        for (auto& m : slot(p)->members)
            if (m.name == n) return *at = m.raw, (KeelProp*)&m;
        return nullptr;
    };
    a.text_get = [](KeelProp* p, const void* at, char* o, int c) {
        return copy(slot(p)->kind == "Tag" ? **(std::string* const*)at : show(*slot(p)), o, c);
    };
    a.text_set = [](KeelProp* p, void* at, const char* v) {
        auto& s = *slot(p);
        if (s.kind == "Bool") return *s.raw = !strcmp(v, "True"), 1;
        if (s.kind == "Enum" && !ENUM_NAMES.count(v)) return 0;
        if (s.kind == "Objects") {
            s.list.clear();
            if (strlen(v) > 2) s.list.resize(1 + std::count(v, v + strlen(v), ','));
            return 1;
        }
        if (s.kind == "Names") { // (None,None), to be filled in
            s.of->tags.assign(strlen(v) > 2 ? 1 + std::count(v, v + strlen(v), ',') : 0, "None");
            s.list.clear();
            for (auto& tag : s.of->tags) s.list.push_back(&tag);
            return 1;
        }
        if (s.kind == "Tag") return **(std::string**)at = v, 1;
        if (s.kind != "Enum" && s.kind != "Name" && s.kind != "Enums") return 0;
        return s.text = v, 1;
    };
    a.array = [](KeelProp* p, const void*, void** d, int* n, KeelProp** in) {
        static Slot item;
        auto& s = *slot(p);
        item.kind = s.kind == "Names" ? "Tag" : "Object";
        if (s.kind != "Objects" && s.kind != "Names") return 0;
        *d = s.list.data();
        *n = (int)s.list.size();
        *in = (KeelProp*)&item;
        return 1;
    };
    a.call_begin = [](KeelObj h, const char* fn) -> KeelFrame* {
        auto sig = SIGNATURES.find(fn);
        if (!thing(h) || sig == SIGNATURES.end()) return nullptr;
        auto f = new Frame{thing(h), fn, {}};
        for (std::string_view l = sig->second; !l.empty();) {
            auto w = l.substr(0, l.find(", "));
            l.remove_prefix((std::min)(l.size(), w.size() + 2));
            bool out = w.starts_with("out "), ret = w.starts_with("ret ");
            if (out || ret) w.remove_prefix(4);
            auto sp = w.find(' ');
            auto s = new_slot(std::string(w.substr(0, sp)), ret ? "ReturnValue" : std::string(w.substr(sp + 1)));
            s->out = out;
            s->ret = ret;
            f->slots.push_back(std::move(s));
        }
        return (KeelFrame*)f;
    };
    a.call_param = [](KeelFrame* k, int i, void** at) -> KeelProp* {
        for (auto& s : ((Frame*)k)->slots)
            if (i < 0 ? s->ret : !s->ret && !i--) return *at = s->raw, (KeelProp*)s.get();
        return nullptr;
    };
    a.call_param_named = [](KeelFrame* k, const char* n, void** at) -> KeelProp* {
        for (auto& s : ((Frame*)k)->slots)
            if (!_stricmp(s->name.c_str(), n)) return *at = s->raw, (KeelProp*)s.get();
        return nullptr;
    };
    a.call_invoke = [](KeelFrame* k) {
        auto& f = *(Frame*)k;
        if (!f.on->alive) return 0;
        std::string l = f.fn + " on " + f.on->name + " (";
        for (auto& s : f.slots)
            if (!s->out && !s->ret) l += (l.back() == '(' ? "" : ", ") + s->name + "=" + show(*s);
        E->calls.push_back(l + ")");
        if (E->answer) E->answer(f);
        return 1;
    };
    a.call_end = [](KeelFrame* k) { delete (Frame*)k; };
    return a;
}
Slot& at(Frame& f, const char* n) {
    for (auto& s : f.slots)
        if (s->name == n) return *s;
    static Slot none;
    return none;
}
template <class T> void put(Slot& s, const T& v) { memcpy(value(s), &v, sizeof v); }
bool called(const std::string& what) { // the start of the line, or a part of it
    for (auto& c : E->calls)
        if (c.find(what) != c.npos) return true;
    return false;
}

void test_calls(Check check) {
    Engine engine;
    E = &engine;
    auto t = table();
    auto old_api = keel::api;
    auto old_self = keel::self;
    keel::api = &t;
    keel::self = nullptr;
    auto ok = [&](const char* what, bool good) {
        check(what, good);
        if (!good)
            for (auto& c : engine.calls) printf("      %s\n", c.c_str());
        engine.calls.clear();
    };
    auto w = make("World", "World"), pawn = make("Pawn", "Character", {"Actor", "Pawn"}),
         pc = make("Controller", "PlayerController", {"Actor", "Controller"}),
         box = make("Box", "StaticMeshActor", {"Actor"}),
         mesh = make("Mesh", "StaticMeshComponent", {"SceneComponent", "ActorComponent"}),
         root = make("Root", "SceneComponent", {"ActorComponent"}), widget = make("Hint", "UserWidget", {"Widget"});
    (void)w;
    pawn->refs["RootComponent"] = root;
    box->refs["RootComponent"] = mesh;
    bool hit = true;
    engine.answer = [&](Frame& f) {
        auto& r = at(f, "ReturnValue");
        if (f.fn == "GetPlayerController") put(r, pc);
        if (f.fn == "GetPlayerPawn") put(r, pawn);
        if (f.fn == "GetPlayerViewPoint")
            put(at(f, "Location"), Vector{1, 2, 3}), put(at(f, "Rotation"), Rotator{0, 90, 0});
        if (f.fn == "GetOwner") put(r, box);
        if (f.fn == "K2_GetActorLocation") put(r, Vector{4, 5, 6});
        if (f.fn == "K2_GetComponentLocation") put(r, Vector{7, 8, 9});
        if (f.fn == "K2_GetActorRotation" || f.fn == "K2_GetComponentRotation") put(r, Rotator{0, 45, 0});
        if (f.fn == "AddComponentByClass" || f.fn == "SpawnSoundAttached") put(r, mesh);
        if (f.fn == "BeginDeferredActorSpawnFromClass" || f.fn == "FinishSpawningActor") put(r, box);
        if (f.fn == "CreateDynamicMaterialInstance" || f.fn == "LoadAsset_Blocking") put(r, mesh);
        if (f.fn == "WasInputKeyJustPressed") *r.raw = at(f, "Key").text == "E";
        if (f.fn == "GetInputMouseDelta") put(at(f, "DeltaX"), 1.5f), put(at(f, "DeltaY"), -2.f);
        if (f.fn == "K2_SetActorLocationAndRotation") *r.raw = 1;
        if (f.fn.ends_with("OverlapActors") || f.fn.starts_with("BoxOverlap")) at(f, "OutActors").list = {box, nullptr};
        if (f.fn.find("TraceSingle") != f.fn.npos) {
            *r.raw = hit;
            for (auto& m : at(f, "OutHit").members) {
                if (m.name == "Distance") put(m, 12.5f);
                if (m.name == "ImpactPoint") put(m, Vector{10, 20, 30});
                if (m.name == "ImpactNormal") put(m, Vector{0, 0, 1});
                if (m.name == "Component") m.text = "/Script/Engine.StaticMeshComponent'/Map.Mesh'";
            }
        }
    };
    Object o_box(handle(box)), o_mesh(handle(mesh)), o_pawn(handle(pawn));
    try {
        ok("where actors and components are", is(keel::location(o_box), {4, 5, 6}) &&
                                                  is(keel::location(o_mesh), {7, 8, 9}) &&
                                                  is(keel::rotation(o_mesh).yaw, 45));
        bool moved = keel::move_to(o_box, {1, 0, 0}) && keel::move_to(o_mesh, {2, 0, 0}, {}, true);
        ok("moving", moved && called("NewLocation=1 0 0, NewRotation=0 45 0, bSweep=false, bTeleport=true") &&
                         called("LocationAndRotation on Mesh (NewLocation=2 0 0, NewRotation=0 0 0, bSweep=true"));
        keel::teleport(o_pawn, {3, 0, 0});
        ok("teleporting", called("K2_TeleportTo on Pawn (DestLocation=3 0 0, DestRotation=0 45 0"));
        keel::attach(o_box, o_pawn, "Hand", "SnapToTarget");
        ok("attaching an actor to a socket",
            called("K2_AttachToComponent on Mesh (Parent=Root, SocketName=Hand, LocationRule=SnapToTarget"));
        keel::add_component(o_box, "PointLightComponent", Transform({0, 0, 5}), o_mesh);
        ok("adding a component",
            called("AddComponentByClass on Box (Class=PointLightComponent, bManualAttachment=true") &&
                called("K2_AttachToComponent") && called("K2_SetRelativeTransform on Mesh (NewTransform=0 0 5"));
        keel::make_actor(Transform({9, 0, 0}));
        ok("making an empty actor", called("ActorClass=StaticMeshActor, SpawnTransform=9 0 0") &&
                                        called("SetMobility on Mesh (NewMobility=Movable") &&
                                        called("FinishSpawningActor"));
        size_t owned = engine.owned.size();
        keel::make_actor(keel::class_of("Door"), Transform(), [](Object a) { keel::place(a, {}); });
        ok("preparing an actor before it lives", engine.calls[1].find("SetRelative") != std::string::npos &&
                                                     called("FinishSpawningActor on GameplayStatics (Actor=Box") &&
                                                     engine.owned.size() == owned + 1);
        bool threw = false;
        try {
            keel::make_actor(keel::class_of("Door"), Transform(), [](Object) { throw keel::Error("no"); });
        } catch (const keel::Error&) { threw = true; }
        ok("a half made actor is taken away", threw && called("K2_DestroyActor on Box"));
        for (auto x : {box, mesh, widget}) keel::destroy(handle(x));
        keel::destroy({});
        ok("destroying", called("K2_DestroyActor on Box") && called("K2_DestroyComponent on Mesh (Object=Box") &&
                             called("RemoveFromParent on Hint"));

        auto h = keel::trace_line({}, {100, 0, 0}, {.ignore = {o_pawn, Object{}}});
        ok("a line trace", h && is(h.distance, 12.5) && is(h.point, {10, 20, 30}) && is(h.normal, {0, 0, 1}) &&
                               h.component == o_mesh && h.actor == o_box && !h.inside &&
                               called("End=100 0 0, TraceChannel=TraceTypeQuery1, bTraceComplex=false, "
                                      "ActorsToIgnore=1"));
        keel::trace_sphere({}, {}, 25, {.profile = "Pawn"});
        ok("a ball by profile", called("SphereTraceSingleByProfile") && called("Radius=25, ProfileName=Pawn"));
        keel::trace_box({}, {}, {1, 2, 3}, {0, 5, 0}, {.channel = "TraceTypeQuery2", .exact = true});
        ok("a box", called("HalfSize=1 2 3, Orientation=0 5 0, TraceChannel=TraceTypeQuery2, bTraceComplex=true"));
        hit = false;
        ok("nothing in the way", !keel::trace_line({}, {}) && !keel::trace_line({}, {}).actor);
        auto near_by = keel::overlap({1, 1, 1}, 300, "Pawn", {o_pawn});
        ok("what is inside a ball", near_by.size() == 2 && near_by[0] == o_box && !near_by[1] &&
                                        called("SpherePos=1 1 1, SphereRadius=300") &&
                                        called("ActorClassFilter=Pawn, ActorsToIgnore=1"));
        ok("what is inside a box",
            keel::overlap({1, 1, 1}, {2, 2, 2}, {0, 9, 0}).size() == 2 && called("BoxExtent=2 2 2, Orientation=0 9 0"));
        auto p = keel::player();
        p.aim(50);
        p.turn({1, 2, 0});
        ok("the player", p && is(p.eyes, {1, 2, 3}) && is(p.forward(), {0, 1, 0}) &&
                             called("Start=1 2 3, End=1 52 3") && called("ActorsToIgnore=1") &&
                             called("SetControlRotation on Controller (NewRotation=1 2 0"));

        keel::Key use{"keys.use", "E"};
        bool first = use.pressed();
        engine.settings["keys.use"] = "F";
        ok("keys follow the setting", first && !use.pressed() && use.name() == "F" && called("Key=F"));
        auto m = keel::mouse_delta();
        use.down(), use.released();
        ok("the mouse", is(m.x, 1.5) && is(m.y, -2));
        {
            keel::InputLock lock(keel::InputLock::Move | keel::InputLock::Act);
            ok("taking the controls", called("SetIgnoreMoveInput on Controller (bNewMoveInput=true") &&
                                          called("DisableInput on Pawn (PlayerController=Controller") &&
                                          !called("SetIgnoreLookInput"));
        }
        ok("giving them back", called("bNewMoveInput=false") && called("EnableInput on Pawn"));
        {
            keel::InputLock lock;
            engine.calls.clear();
            keel::detail::exit(); // what happens when the mod is switched off
            ok("the mod's end gives them back", called("bNewLookInput=false") && called("EnableInput"));
        }
        ok("only once", engine.calls.empty());

        keel::material("/Game/M.M", {{"Metallic", 0.5}, {"Tint", keel::Color{1, 0, 0, 1}}, {"Map", o_mesh}});
        ok("a material", called("CreateDynamicMaterialInstance on KismetMaterialLibrary (WorldContextObject=World, "
                                "Parent=Mesh, OptionalName=, CreationFlags=1") &&
                             called("SetScalarParameterValue on Mesh (ParameterName=Metallic, Value=0.5") &&
                             called("SetVectorParameterValue on Mesh (ParameterName=Tint") &&
                             called("SetTextureParameterValue on Mesh (ParameterName=Map, Value=Mesh"));
        keel::play(o_mesh, {1, 2, 3}, 0.5);
        keel::play(o_mesh);
        keel::play({}, 1);
        ok("sounds", engine.calls.size() == 2 && called("Location=1 2 3, Rotation=0 0 0, VolumeMultiplier=0.5") &&
                         called("PlaySound2D") && called("bIsUISound=true"));
        keel::SoundLoop loop(o_mesh, o_box), silent;
        loop.set(0.5, 1.2);
        silent.set(1);
        ok("a loop starts", called("AttachToComponent=Mesh") && called("Play on Mesh") &&
                                called("NewVolumeMultiplier=0.5") && called("NewPitchMultiplier=1.2"));
        loop.stop();
        loop.stop();
        ok("and fades out once", engine.calls.size() == 1 && called("FadeOut on Mesh (FadeOutDuration=0.25, "
                                                                    "FadeVolumeLevel=0, FadeCurve=Linear"));
    } catch (const std::exception& e) { printf("      %s\n", e.what()), ok("no SDK function throws", false); }

    keel::Setting<double> speed{"speed.travel", 600};
    keel::Setting<bool> on{"on", true};
    keel::Setting<int> count{"count", 3};
    keel::Setting<std::string> name{"name", "none"};
    keel::Setting<keel::Color> tint{"tint", {1, 0, 0, 1}};
    check("settings without a value", speed == 600 && on && count == 3 && name.get() == "none" && is(tint->r, 1));
    engine.settings = {
        {"speed.travel", "750.5"}, {"on", "no"}, {"count", "7"}, {"name", std::string(300, 'x')}, {"tint", "#0080ff"}};
    check("settings follow a change", speed == 750.5 && !on && count == 7 && name->size() == 300 &&
                                          is(tint->g, 0.21586050011389926) && is(tint->b, 1));
    engine.settings["speed.travel"] = "fast";
    engine.settings["tint"] = "red";
    check("settings that make no sense", speed == 600 && is(tint->r, 1) && is(tint->g, 0));
    speed.set(0.1), on.set(true), count.set(-2), name.set("a b"), tint.set(keel::hex("#0a80d0"));
    check("settings the mod changes", engine.saved == 5 && engine.settings["speed.travel"] == "0.1" &&
                                          engine.settings["on"] == "true" && engine.settings["count"] == "-2" &&
                                          engine.settings["name"] == "a b" && engine.settings["tint"] == "#0a80d0" &&
                                          speed == 0.1 && on && count == -2);
    check("references in the engine's words",
        keel::detail::reference_path("\"/Script/Engine.Mesh'/Game/A.A:L.B'\"") == "/Game/A.A:L.B" &&
            keel::detail::reference_path("\"/Game/A.A\"") == "/Game/A.A" &&
            keel::detail::reference_path("None").empty());
    check("no errors were logged", engine.errors == 0);
    keel::api = old_api;
    keel::self = old_self;
    E = nullptr;
}

// A deck that only a mod has, on a ship that moves: saving, and loading with and without the mod.
void test_ground(Check check) {
    using Note = keel::detail::Note;
    Note n{"my-deck", {-2700.3, 0, 3}, {1, -2, 3}, 90, -10};
    auto same = Note::parse(n.text());
    check("a note survives being written", same && same->name == "my-deck" && is(same->spot, {-2700.3, 0, 3}) &&
                                               is(same->left, {1, -2, 3}) && is(same->yaw, 90) && is(same->pitch, -10));
    auto longer = Note::parse(n.text() + " 7 x"), shorter = Note::parse("KeelGround my-deck 1 2 3 4 5 6 7 8");
    check("notes of other versions",
        longer && is(longer->pitch, -10) && shorter && is(shorter->pitch, 8) && !shorter->stayed);
    check("other tags are no notes", !Note::parse("Restored") && !Note::parse("KeelGround my-deck 1 2") &&
                                         !Note::parse("Other my-deck 1 2 3 4 5 6 7 8 0") && !Note::parse(""));
    keel::Frame ship{{1000, 0, 0}, {0, 90, 0}};
    check(
        "in and out of a frame", is(ship.out({100, 0, 5}), {1000, 100, 5}) && is(ship.in({1000, 100, 5}), {100, 0, 5}));

    Engine engine;
    E = &engine;
    auto t = table();
    auto old_api = keel::api;
    auto old_self = keel::self;
    keel::api = &t;
    keel::self = nullptr;
    make("World", "World");
    auto pc = make("Controller", "PlayerController", {"Actor", "Controller"});
    auto pawn = make("Pawn", "Hero", {"Actor", "Pawn", "VoyageCharacter"});
    pawn->tags = {"One", "Two \"and\" C:\\Three"};
    Vector at_{};
    Rotator look{-10, 100, 0};
    engine.answer = [&](Frame& f) {
        auto& r = at(f, "ReturnValue");
        if (f.fn == "GetPlayerController") put(r, pc);
        if (f.fn == "GetPlayerPawn") put(r, pawn);
        if (f.fn == "K2_GetActorLocation") put(r, at_);
        if (f.fn == "GetControlRotation") put(r, look);
        if (f.fn == "SetControlRotation") memcpy(&look, at(f, "NewRotation").raw, sizeof look);
        if (f.fn == "K2_TeleportTo") memcpy(&at_, at(f, "DestLocation").raw, sizeof at_), *r.raw = 1;
        if (f.fn == "K2_SetActorLocationAndRotation") memcpy(&at_, at(f, "NewLocation").raw, sizeof at_), *r.raw = 1;
    };
    bool built = true, room = true;
    int back = 0;
    auto deck = [&] {
        keel::detail::Grounds g;
        g.add({.name = "my-deck",
            .frame = [&] { return built ? std::optional(ship) : std::nullopt; },
            .spot = [](auto&, Vector p) { return p.x > 100 ? std::optional(p) : std::nullopt; },
            .leave =
                [&](auto&) {
                    if (room) at_ = ship.out({50, 0, 0});
                    return room;
                },
            .back = [&](auto&) { ++back; }});
        return g;
    };
    const std::vector<std::string> plain = pawn->tags;
    auto g = deck();
    at_ = ship.out({50, 0, 0});
    check("who is somewhere else stays there", !g.step_aside() && pawn->tags == plain && is(at_, ship.out({50, 0, 0})));
    room = false;
    at_ = ship.out({300, 20, 5});
    check("no room to step aside: a note all the same",
        !g.step_aside() && pawn->tags.size() == 3 && is(at_, ship.out({300, 20, 5})));
    auto without_room = pawn->tags;
    g.step_back();
    g.saved();
    check("which goes after the save", pawn->tags == plain && is(at_, ship.out({300, 20, 5})));
    room = true;
    check("stepping aside", g.step_aside() && is(at_, ship.out({50, 0, 0})) && pawn->tags.size() == 3);
    auto in_the_save = pawn->tags;
    ship.origin.x += 40; // it goes on meanwhile
    g.step_back();
    check("back at once, the note is still there", is(at_, ship.out({300, 20, 5})) && pawn->tags.size() == 3);
    at_ = ship.out({310, 20, 5});
    g.saved();
    check("saved: one can go on walking", is(at_, ship.out({310, 20, 5})) && pawn->tags == plain);

    auto load = [&](Vector where) { // a new game, the mod not ready yet
        at_ = where;
        pawn->tags = plain;
        look = {};
        built = false;
        back = 0;
        g = deck();
        g.tick(0.02f);
        pawn->tags = in_the_save; // the game hands them back a little later
        for (int i = 0; i < 20; ++i) g.tick(0.02f);
    };
    ship = {{5000, 70, 0}, {0, -30, 0}};
    load(ship.out({52, 3, 0}));
    bool waits = is(at_, ship.out({52, 3, 0})) && !g.step_aside() && pawn->tags == in_the_save;
    check("waiting for the deck, also over a save", waits && !back);
    built = true;
    g.tick(0.02f);
    check("back on the deck after loading",
        is(at_, ship.out({300, 20, 5}), 0.1) && is(look, {-10, -20, 0}) && pawn->tags == plain && back == 1);
    load(ship.out({52, 3, 0}));
    at_ = ship.out({50, 900, 0});
    built = true;
    g.tick(0.02f);
    check("who walked away is left alone", is(at_, ship.out({50, 900, 0})) && pawn->tags == plain && !back);

    std::swap(in_the_save, without_room);
    load(ship.out({300, -900, -2000}));
    built = true;
    g.tick(0.02f);
    check("who fell into the sea is picked up", is(at_, ship.out({300, 20, 5}), 0.1) && pawn->tags == plain);
    std::swap(in_the_save, without_room);
    load(ship.out({50, 0, 0}));
    for (int i = 0; i < 130; ++i) g.tick(1);
    built = true;
    g.tick(0.02f);
    check("a floor that comes too late is no surprise", is(at_, ship.out({50, 0, 0})) && pawn->tags == plain && !back);

    pawn->tags = {"One", "KeelGround my-deck unreadable", "KeelGround somebody-else 1 2 3"};
    g = deck();
    g.step_aside();
    check("old notes go, those of other mods stay",
        pawn->tags == std::vector<std::string>{"One", "KeelGround somebody-else 1 2 3"});

    int refused = 0;
    for (auto name : {"", "two words", "quo\"te", "my-deck"}) try {
            g.add({name, [] { return std::optional<keel::Frame>(); },
                [](auto&, Vector) { return std::optional<Vector>(); }, [](auto&) { return true; }});
        } catch (const keel::Error&) { ++refused; }
    check("names that cannot be saved", refused == 4 && !engine.errors);
    keel::api = old_api;
    keel::self = old_self;
    E = nullptr;
}

// One triangle of a roof in Blender's numbers, seen from above against the clock, as Blender has it.
void test_blender_model(Check check) {
    auto m = keel::Model::parse("o roof\n#pivot 1 2 3\nv 0 0 1\nv 1 0 1\nv 0 1 1\nvt 0 0\nvt 1 0\nvt 0 1\nvn 0 0 1\n"
                                "vn 0 1 0\nf 1/1/1 2/2/1 3/3/1\nf 1/1/2 2/2/2 3/3/2\n",
        keel::Model::Blender);
    auto& p = m.part("roof");
    auto& s = p.sections[0];
    auto &a = s.points[s.triangles[0]], &b = s.points[s.triangles[1]], &c = s.points[s.triangles[2]];
    check("a model from Blender", is(p.pivot, {100, -200, 300}) && is(b, {100, 0, 100}) && is(c, {0, -100, 100}) &&
                                      is(s.normals[3], {0, -1, 0}) && is(s.uv[2].y, 0) && is(s.uv[0].y, 1));
    check("its faces look outwards", dot(cross(b - a, c - a), s.normals[0]) < 0);
}
} // namespace
void test_sdk(Check check) {
    test_math(check);
    test_calls(check);
    test_ground(check);
    test_blender_model(check);
}
