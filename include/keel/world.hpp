// SPDX-License-Identifier: MIT-0
// Things in the world: where they are, moving them, making them, and finding out what is in the way.
//   auto p = keel::player();
//   if (auto hit = p.aim(500)) keel::log("you look at " + hit.actor.name());
//   auto post = keel::make_actor(keel::Transform(p.eyes));
// All of it belongs on the game thread. Everything made here goes away together with your mod.
// Objects may be actors or components. For an empty or destroyed one the functions throw, except destroy().
#pragma once
#include <keel/math.hpp>
#include <map>

namespace keel {
namespace detail {
inline const char* pick(const Object& o, const char* actor, const char* component) {
    return o.is_a("Actor") ? actor : component;
}
} // namespace detail
// The part of an actor everything else hangs on. A component is its own root.
inline Object root(const Object& o) { return o.is_a("Actor") ? o.get<Object>("RootComponent") : o; }

inline Vector location(const Object& o) {
    return o.call<Vector>(detail::pick(o, "K2_GetActorLocation", "K2_GetComponentLocation"));
}
inline Rotator rotation(const Object& o) {
    return o.call<Rotator>(detail::pick(o, "K2_GetActorRotation", "K2_GetComponentRotation"));
}

// Puts something somewhere at once. With sweep it stops at the first thing in the way. False if it did not move an
// actor; scenery that is not movable stays where it is (see make_movable).
inline bool move_to(const Object& o, Vector to, Rotator turn, bool sweep = false) {
    bool actor = o.is_a("Actor");
    Invoke f(o, actor ? "K2_SetActorLocationAndRotation" : "K2_SetWorldLocationAndRotation");
    f.set("NewLocation", to).set("NewRotation", turn).set("bSweep", sweep).set("bTeleport", !sweep).run();
    return !actor || f.get<bool>();
}
inline bool move_to(const Object& o, Vector to) { return move_to(o, to, rotation(o)); }
// Moves a component relative to what it hangs on. For something that moves every frame, call it only when it changed.
inline void place(const Object& component, const Transform& at) {
    Invoke(component, "K2_SetRelativeTransform").set("NewTransform", at).set("bTeleport", true).run();
}
// Moves an actor only to where it fits, a little aside if need be, and returns false if there is no room. The way to
// send the player somewhere.
inline bool teleport(const Object& actor, Vector to, Rotator turn) {
    return actor.call<bool>("K2_TeleportTo", to, turn);
}
inline bool teleport(const Object& actor, Vector to) { return teleport(actor, to, rotation(actor)); }
inline void make_movable(const Object& o) { root(o).call("SetMobility", "Movable"); }

// An actor, a component or a widget. Fine to call for something that is gone already.
inline void destroy(const Object& o) {
    if (!o) return;
    if (o.is_a("Actor"))
        o.call("K2_DestroyActor");
    else if (o.is_a("ActorComponent"))
        o.call("K2_DestroyComponent", o.call<Object>("GetOwner"));
    else if (o.is_a("Widget"))
        o.call("RemoveFromParent");
    else
        throw Error(o.path() + " is not an actor, a component or a widget");
}

// Hangs a component or a whole actor on another one. It keeps its own offset, now counted from the new parent, or, with
// "KeepWorld", stays where it is; "SnapToTarget" puts it right onto the parent or the socket.
inline void attach(
    const Object& child, const Object& parent, const std::string& socket = {}, const char* rule = "KeepRelative") {
    Invoke f(root(child), "K2_AttachToComponent");
    f.set("Parent", root(parent)).set("LocationRule", rule).set("RotationRule", rule).set("ScaleRule", rule);
    if (!socket.empty()) f.set("SocketName", socket);
    f.run();
}
// Adds a component to an actor, at a place relative to the actor or to `parent`, one of its components.
//   auto lamp = keel::add_component(post, "PointLightComponent", keel::Transform({0, 0, 200}));
inline Object add_component(const Object& actor, const char* cls, const Transform& at = {}, const Object& parent = {}) {
    auto type = class_of(cls);
    if (!type) throw Error("no component class called '" + std::string(cls) + "'");
    auto c = own(Invoke(actor, "AddComponentByClass")
            .set("Class", type)
            .set("bManualAttachment", (bool)parent)
            .set("RelativeTransform", at)
            .run()
            .get<Object>());
    if (!c) throw Error("cannot add a " + std::string(cls) + " to " + actor.path());
    if (parent) {
        attach(c, parent);
        place(c, at);
    }
    return c;
}

// Makes an actor. `prepare` runs before the actor starts to live: the place to set what it reads only once.
//   auto l = keel::make_actor(cls, at, [](keel::Object a) { a.set("Height", keel::Vector{0, 0, -400}); });
inline Object make_actor(const Object& cls, const Transform& at, const std::function<void(Object)>& prepare = {}) {
    if (!prepare) return own(spawn(cls, at));
    auto lib = statics("GameplayStatics");
    auto a = own(Invoke(lib, "BeginDeferredActorSpawnFromClass")
            .set("WorldContextObject", world())
            .set("ActorClass", cls)
            .set("SpawnTransform", at)
            .set("CollisionHandlingOverride", "AlwaysSpawn")
            .run()
            .get<Object>());
    if (!a) throw Error("could not spawn " + cls.path());
    try {
        prepare(a);
    } catch (...) {
        attempt([&] { destroy(a); });
        throw;
    }
    Invoke(lib, "FinishSpawningActor").set("Actor", a).set("SpawnTransform", at).run();
    return a;
}
// Makes an empty actor that can be moved, to hang models, lights and sounds on.
inline Object make_actor(const Transform& at) {
    auto a = make_actor(class_of("StaticMeshActor"), at);
    make_movable(a);
    return a;
}

// ---------------------------------------------------------------- what is in the way
struct Hit {
    bool found = false;
    bool inside = false; // it started inside of something; point and normal mean little then
    double distance = 0; // from the start
    Vector point;        // on the surface that was touched
    Vector normal;       // away from that surface
    Vector stop;         // where the middle of the ball or box was; the same as point for a line
    // Much of the game's scenery is drawn without objects: then both are empty although something was hit.
    Object component, actor;
    explicit operator bool() const { return found; }
};
struct TraceOptions {
    std::vector<Object> ignore; // actors
    // "TraceTypeQuery1" is what blocks the view, "TraceTypeQuery2" what blocks a camera
    const char* channel = "TraceTypeQuery1";
    // a collision profile instead of a channel: "Pawn" finds what stops a character, "BlockAllDynamic" what stops
    // things
    const char* profile = nullptr;
    bool exact = false; // against the visible triangles instead of the simple shapes, slower
};
namespace detail {
// From "/Script/Engine.StaticMeshComponent'/Game/Map.Map:PersistentLevel.X.Mesh'", as the engine writes references.
inline std::string reference_path(const std::string& s) {
    auto a = s.find('\''), b = s.rfind('\'');
    if (a != s.npos && b > a) return s.substr(a + 1, b - a - 1);
    std::string r;
    for (char c : s)
        if (c != '"' && c != '\'') r += c;
    return r == "None" ? std::string{} : r;
}
// Looking an object up by its path goes through all objects, so what was met before is remembered.
inline Object referenced(const std::string& text) {
    static std::map<std::string, Object> known;
    auto path = reference_path(text);
    if (path.empty()) return {};
    if (known.size() > 2000) known.clear();
    auto& o = known[path];
    if (!o) o = find(path.c_str());
    return o;
}
inline std::vector<Object> living(const std::vector<Object>& all) { // the engine must not get one that is gone
    std::vector<Object> r;
    for (auto& o : all)
        if (o) r.push_back(o);
    return r;
}
template <class F> Hit trace(const char* shape, Vector from, Vector to, const TraceOptions& how, F more) {
    std::string fn = std::string(shape) + "TraceSingle" + (how.profile ? "ByProfile" : "");
    Invoke f(statics("KismetSystemLibrary"), fn.c_str());
    f.set("WorldContextObject", world())
        .set("Start", from)
        .set("End", to)
        .set("bTraceComplex", how.exact)
        .set("ActorsToIgnore", living(how.ignore));
    if (how.profile)
        f.set("ProfileName", std::string(how.profile));
    else
        f.set("TraceChannel", std::string(how.channel));
    more(f);
    Hit h;
    h.found = f.run().template get<bool>();
    if (!h.found) return h;
    h.inside = f.template get<bool>("OutHit.bStartPenetrating");
    h.distance = f.template get<double>("OutHit.Distance");
    h.point = f.template get<Vector>("OutHit.ImpactPoint");
    h.normal = f.template get<Vector>("OutHit.ImpactNormal");
    h.stop = f.template get<Vector>("OutHit.Location");
    h.component = referenced(f.template get<std::string>("OutHit.Component"));
    if (h.component) h.actor = h.component.template call<Object>("GetOwner");
    return h;
}
} // namespace detail
// What a straight line meets first.
//   auto floor = keel::trace_line(at, {at.x, at.y, at.z - 500}, {.ignore = {pawn}});
inline Hit trace_line(Vector from, Vector to, const TraceOptions& how = {}) {
    return detail::trace("Line", from, to, how, [](Invoke&) {});
}
// What a ball meets first on that way. For cameras and for things that need some room.
inline Hit trace_sphere(Vector from, Vector to, double radius, const TraceOptions& how = {}) {
    return detail::trace("Sphere", from, to, how, [&](Invoke& f) { f.set("Radius", radius); });
}
// What a box meets first. half: from its middle to its sides.
inline Hit trace_box(Vector from, Vector to, Vector half, Rotator turn = {}, const TraceOptions& how = {}) {
    return detail::trace("Box", from, to, how, [&](Invoke& f) { f.set("HalfSize", half).set("Orientation", turn); });
}

namespace detail {
template <class F>
std::vector<Object> overlap(const char* fn, const char* cls, const std::vector<Object>& ignore, F more) {
    auto type = class_of(cls);
    if (!type) return {}; // nothing of that kind is loaded
    Invoke f(statics("KismetSystemLibrary"), fn);
    f.set("WorldContextObject", world())
        .set("ObjectTypes", // the engine's six: static, moving, characters, physics, vehicles, breakable
            std::string("(ObjectTypeQuery1,ObjectTypeQuery2,ObjectTypeQuery3,ObjectTypeQuery4,ObjectTypeQuery5,"
                        "ObjectTypeQuery6)"))
        .set("ActorClassFilter", type)
        .set("ActorsToIgnore", living(ignore));
    more(f);
    return f.run().template get<std::vector<Object>>("OutActors");
}
} // namespace detail
// All actors of a class that touch a ball or a box. Only things with collision are found.
//   for (auto& a : keel::overlap(p.eyes, 300, "Pawn", {p.pawn})) ...
inline std::vector<Object> overlap(
    Vector middle, double radius, const char* cls = "Actor", const std::vector<Object>& ignore = {}) {
    return detail::overlap(
        "SphereOverlapActors", cls, ignore, [&](Invoke& f) { f.set("SpherePos", middle).set("SphereRadius", radius); });
}
inline std::vector<Object> overlap(
    Vector middle, Vector half, Rotator turn = {}, const char* cls = "Actor", const std::vector<Object>& ignore = {}) {
    return detail::overlap("BoxOverlapActorsWithOrientation", cls, ignore,
        [&](Invoke& f) { f.set("BoxPos", middle).set("BoxExtent", half).set("Orientation", turn); });
}

// ---------------------------------------------------------------- the player
struct Player { // as things are at this moment: ask again in the next frame
    Object pawn, controller;
    Vector eyes;  // where the picture is taken from
    Rotator look; // and in which direction
    explicit operator bool() const { return (bool)pawn; }
    Vector forward() const { return math::forward(look); }
    // What is in the middle of the picture, at most `reach` cm away.
    Hit aim(double reach = 300, TraceOptions how = {}) const {
        using namespace math;
        if (!pawn) return {};
        how.ignore.push_back(pawn);
        return trace_line(eyes, eyes + forward() * reach, how);
    }
    void turn(Rotator to) const { controller.call("SetControlRotation", to); }
};
// Empty in the main menu and while a map loads.
inline Player player() {
    Player p;
    p.controller = player_controller();
    p.pawn = player_pawn();
    if (!p.controller || !p.pawn) return {};
    Invoke v(p.controller, "GetPlayerViewPoint");
    v.run();
    p.eyes = v.get<Vector>("Location");
    p.look = v.get<Rotator>("Rotation");
    return p;
}
} // namespace keel
