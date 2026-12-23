#include <set>
// Development tool: look around the loaded world from a terminal.
#include <keel/keel.hpp>
#include <keel/model.hpp>
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <fstream>
#include <map>
#include <sstream>
using keel::Object;
using keel::Vector;
static std::string f(const char* fmt, ...) {
    char b[1024];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    return b;
}
static double dist(Vector a, Vector b) {
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
}
static std::string low(std::string s) {
    for (auto& c : s) c = (char)tolower(c);
    return s;
}
static bool god = true;
static Object god_pawn;
static void protect() { // on by default: a test session should not end because a mob found the tester
    auto p = keel::player_pawn();
    if (!p) return;
    if (!god) {
        if (god_pawn) {
            god_pawn.set("bCanBeDamaged", true);
            god_pawn.get<Object>("SurvivalComponent").set("bGenerateDeathEvent", true);
            god_pawn = {};
        }
        return;
    }
    if (!p.has("SurvivalComponent")) return;
    auto s = p.get<Object>("SurvivalComponent");
    if (!s) return;
    p.set("bCanBeDamaged", false);
    s.set("bGenerateDeathEvent", false);
    s.call<bool>("SetAttributeValue", "Health", 100.0, true);
    god_pawn = p;
    auto m = p.get<Object>("PlayerModuleComponent");
    if (!m) return;
    double max = m.call<double>("GetMaxResourceAmount", "Electricity"),
           have = m.call<double>("GetResourceAmount", "Electricity");
    if (have < max) m.call<double>("AddResource", "Electricity", max - have);
}
static bool cull = true;
static int culled;
static void remove_mobs() { // hostile creatures only: companions and story characters stay
    auto me = keel::player_pawn();
    if (!cull || !me) return;
    auto at = me.call<Vector>("K2_GetActorLocation");
    for (auto o : keel::find_all("Pawn")) {
        auto n = o.cls().name();
        if (n.rfind("BP_NPC_", 0) != 0 || low(n).find("companion") != n.npos || low(n).find("teddy") != n.npos ||
            o.path().find("PersistentLevel") == std::string::npos)
            continue;
        if (dist(o.call<Vector>("K2_GetActorLocation"), at) > 60000) continue;
        o.call("K2_DestroyActor");
        ++culled;
        keel::api->log(keel::self, 1, ("removed " + n).c_str());
    }
    // the small ones are particles, not actors
    for (auto o : keel::find_all("VoyageSwarmHandler"))
        if (o.path().find("PersistentLevel") != std::string::npos)
            for (Vector w : {at, Vector{668000, 222000, 1500}})
                keel::Invoke(o, "KillParticlesInRadius").set("Location", w).set("Radius", 20000.f).run();
    for (auto o : keel::find_all("BP_DynamicMeshActor_C")) { // and the scrap they drop
        if (o.path().find("PersistentLevel") == std::string::npos) continue;
        auto i = o.get<Object>("CurrentVisualizeItem");
        if (!i) continue;
        auto t = i.path();
        bool left = false;
        for (auto k : {"/Trash/RandomScraps/", "DA_ItemLoot_Robot_", "DA_ItemLoot_Swarm_", "DA_Material_Bio_"})
            left |= t.find(k) != t.npos;
        if (!left) continue;
        auto w = o.call<Vector>("K2_GetActorLocation");
        if (fabs(w.x - 668000) < 12000 && fabs(w.y - 222000) < 14000) o.call("K2_DestroyActor"), ++culled;
    }
    for (auto o : keel::find_all("Actor")) { // eggs, swarms and what makes them, around the two cranes of the dock
        auto n = o.cls().name();
        bool egg = n.find("EggSack") != n.npos || n.find("Eggsack") != n.npos;
        if (!egg && n != "BP_SwarmSpawnerActor_C" && n != "BP_NPC_Spawner_C" && n != "BP_Night_Swarm_Spawner_C")
            continue;
        if (o.path().find("PersistentLevel") == std::string::npos || !o.get<Object>("RootComponent")) continue;
        auto w = o.call<Vector>("K2_GetActorLocation");
        if (fabs(w.x - 668000) > 12000 || fabs(w.y - 222000) > 14000) continue;
        o.call("K2_DestroyActor");
        ++culled;
        keel::api->log(keel::self, 1, ("removed " + n).c_str());
    }
}
static float since;
static bool place(Object a, Vector v, keel::Rotator r, bool sweep) {
    keel::detail::Frame f{keel::api->call_begin(a.raw(), "K2_SetActorLocationAndRotation")};
    void* at;
    auto arg = [&](const char* n) { return keel::api->call_param_named(f.f, n, &at); };
    auto p = arg("NewLocation");
    keel::detail::write(p, at, v);
    p = arg("NewRotation");
    keel::detail::write(p, at, r);
    p = arg("bSweep");
    keel::detail::write(p, at, sweep);
    p = arg("bTeleport");
    keel::detail::write(p, at, !sweep);
    keel::api->call_invoke(f.f);
    p = keel::api->call_param(f.f, -1, &at);
    return keel::detail::read<bool>(p, at);
}
static Object nearest(Vector to) {
    Object best;
    double d = 1e9;
    for (auto o : keel::find_all("Actor")) {
        if (o.cls().name().rfind("BP_Inventory_Container_Large", 0) ||
            o.path().find("PersistentLevel") == std::string::npos)
            continue;
        double x = dist(o.call<Vector>("K2_GetActorLocation"), to);
        if (x < d) d = x, best = o;
    }
    return best;
}
static std::string saved_data(Object c, const char* component = "VoyagePersistentActor") {
    keel::detail::Frame q{
        keel::api->call_begin(keel::find_first("VoyagePersistentSubsystem").raw(), "GetPersistentData")};
    void* at;
    auto p = keel::api->call_param_named(q.f, "InComponent", &at);
    keel::detail::write(p, at, c.get<Object>(component));
    keel::api->call_invoke(q.f);
    p = keel::api->call_param_named(q.f, "OutPersistentData", &at);
    return keel::detail::read<std::string>(p, at);
}
struct Shot {
    double t;
    double v[7]; // x y z pitch yaw fov, and 1: jump here instead of gliding
};
static std::vector<Shot> shots;
static double film_time, film_step, film_end;
static bool film_ui; // with the game's interface
static Object film_cam;
static std::string film(const std::string& a) {
    auto pc = keel::player_controller();
    auto engine = keel::find_first("GameEngine");
    if (a == "at") return shots.empty() ? "done" : std::to_string(film_time);
    if (a == "off") {
        shots.clear();
        engine.set("bUseFixedFrameRate", false);
        if (auto h = pc.get<Object>("MyHUD")) h.set("bShowHUD", true);
        keel::Invoke(pc, "SetViewTargetWithBlend").set("NewViewTarget", keel::player_pawn()).run();
        if (film_cam) film_cam.call("K2_DestroyActor");
        film_cam = {};
        return "ok";
    }
    std::istringstream in(a);
    std::string file;
    double fps = 30;
    in >> file >> fps;
    std::string ui;
    if (file == "view") { // what the player sees, for that many seconds: film view <seconds> <fps> [ui]
        film_end = fps;
        in >> fps;
    }
    in >> ui;
    film_ui = ui == "ui";
    if (auto h = pc.get<Object>("MyHUD")) h.set("bShowHUD", film_ui);
    std::ifstream f(file);
    shots.clear();
    for (std::string l; std::getline(f, l);) {
        std::istringstream s(l);
        Shot k{};
        if (!(s >> k.t)) continue;
        for (auto& v : k.v) s >> v;
        shots.push_back(k);
    }
    if (shots.size() < 2 && file != "view") return "nothing to film";
    engine.set("FixedFrameRate", (float)fps), engine.set("bUseFixedFrameRate", true);
    film_time = 0, film_step = 1 / fps;
    if (file == "view") return shots.assign(1, Shot{film_end, {}}), "filming";
    film_cam =
        keel::spawn(keel::class_of("CameraActor"), keel::Transform({shots[0].v[0], shots[0].v[1], shots[0].v[2]}));
    film_cam.get<Object>("CameraComponent").set("bConstrainAspectRatio", false);
    keel::Invoke(pc, "SetViewTargetWithBlend").set("NewViewTarget", film_cam).run();
    return std::to_string(shots.size()) + " places";
}
static void console(const std::string& c) {
    keel::Invoke(keel::statics("KismetSystemLibrary"), "ExecuteConsoleCommand")
        .set("WorldContextObject", keel::world())
        .set("Command", c)
        .run();
}
static void film_tick() {
    if (shots.empty()) return;
    if (film_time > shots.back().t) return (void)film("off");
    if (shots.size() == 1) { // no camera of its own
        console(film_ui ? "shot showui" : "shot");
        film_time += film_step;
        return;
    }
    size_t i = 1;
    while (i + 1 < shots.size() && shots[i].t <= film_time) ++i;
    auto &a = shots[i - 1], &b = shots[i];
    auto &p = i > 1 && !a.v[6] ? shots[i - 2] : a, &n = i + 1 < shots.size() && !shots[i + 1].v[6] ? shots[i + 1] : b;
    double u = std::clamp((film_time - a.t) / (b.t - a.t), 0., 1.), now[6];
    if (b.v[6]) u = 0;
    for (int k = 0; k < 6; ++k) { // a smooth curve through all places
        double m0 = (b.v[k] - p.v[k]) / (b.t - p.t) * (b.t - a.t), m1 = (n.v[k] - a.v[k]) / (n.t - a.t) * (b.t - a.t);
        double u2 = u * u, u3 = u2 * u;
        now[k] = (2 * u3 - 3 * u2 + 1) * a.v[k] + (u3 - 2 * u2 + u) * m0 + (3 * u2 - 2 * u3) * b.v[k] + (u3 - u2) * m1;
    }
    if (film_cam) {
        keel::Invoke(film_cam, "K2_SetActorLocationAndRotation")
            .set("NewLocation", Vector{now[0], now[1], now[2]})
            .set("NewRotation", keel::Rotator{now[3], now[4], 0})
            .set("bTeleport", true)
            .run();
        film_cam.get<Object>("CameraComponent").call("SetFieldOfView", (float)now[5]);
    }
    console(film_ui ? "shot showui" : "shot");
    film_time += film_step;
}
KEEL_MOD {
    keel::on_tick([](float) { film_tick(); });
    keel::command("csaved", "csaved x y z: what the game remembers about the nearest container", [](std::string a) {
        Vector v;
        std::istringstream(a) >> v.x >> v.y >> v.z;
        auto c = nearest(v);
        if (!c) return std::string("none");
        auto d = saved_data(c);
        auto t = d.find("Transform=(");
        return d.substr(t, 220);
    });
    keel::command("psaved", "what the game remembers about where the player is", [](std::string) {
        auto d = saved_data(keel::player_pawn(), "PersistentComponent");
        auto t = d.find("Transform=(");
        return t == d.npos ? d.substr(0, 400) : d.substr(t, 220);
    });
    // photographs of what a material looks like on a flat square, straight from the renderer: for laying out texture
    // coordinates
    struct Shot {
        std::string file, mat, kind;
        double u0, v0, u1, v1;
    };
    static std::vector<Shot> shots;
    static Object shot_wall, shot_eye, shot_target, shot_mesh;
    static int shot_frame, shot_size = 2048;
    keel::command("swatch",
        "swatch <file.png> <material> [base|normal|lit] [u0 v0 u1 v1]: photograph a material on a square; several may "
        "be asked for in a row",
        [](std::string a) {
            std::istringstream t(a);
            Shot q{"", "", "base", 0, 0, 1, 1};
            t >> q.file >> q.mat >> q.kind >> q.u0 >> q.v0 >> q.u1 >> q.v1;
            if (t.fail() && q.u1 == 0) q.u0 = q.v0 = 0, q.u1 = q.v1 = 1;
            shots.push_back(q);
            return std::to_string(shots.size()) + " waiting";
        });
    keel::on_tick([](float) {
        if (shots.empty()) {
            if (shot_wall) {
                shot_wall.call("K2_DestroyActor");
                shot_eye.call("K2_DestroyActor");
                shot_wall = shot_eye = shot_mesh = {};
                shot_frame = 0;
            }
            return;
        }
        auto q = shots.front();
        Vector o = keel::player_pawn().call<Vector>("K2_GetActorLocation");
        o.z += 3000;
        if (!shot_wall) {
            shot_wall = keel::spawn(keel::class_of("StaticMeshActor"), keel::Transform(o));
            shot_wall.get<Object>("RootComponent").call("SetMobility", "Movable");
            shot_eye = keel::spawn(keel::class_of("SceneCapture2D"), keel::Transform(Vector{o.x - 150, o.y, o.z}));
            shot_target = keel::Invoke(keel::statics("KismetRenderingLibrary"), "CreateRenderTarget2D")
                              .set("WorldContextObject", keel::world())
                              .set("Width", shot_size)
                              .set("Height", shot_size)
                              .set("Format", "RTF_RGBA8")
                              .run()
                              .get<Object>();
            auto c = shot_eye.get<Object>("CaptureComponent2D");
            c.set("bCaptureEveryFrame", true);
            c.set("bAlwaysPersistRenderingState", true);
            c.set("ProjectionType", "Orthographic");
            c.set("OrthoWidth", 200.f);
            c.set("TextureTarget", shot_target);
            shot_frame = 0;
        }
        auto c = shot_eye.get<Object>("CaptureComponent2D");
        if (shot_frame == 0) {
            if (shot_mesh) shot_mesh.call("K2_DestroyComponent", shot_mesh);
            shot_mesh = {};
            auto m = keel::load(q.mat.c_str());
            if (!m) {
                keel::log("no material " + q.mat);
                shots.erase(shots.begin());
                return;
            }
            keel::Model::Part part;
            part.sections.push_back({});
            auto& s = part.sections[0];
            s.material = "m";
            s.points = {{0, -100, 100}, {0, 100, 100}, {0, 100, -100}, {0, -100, -100}};
            for (int i = 0; i < 4; ++i) {
                s.normals.push_back({-1, 0, 0});
                s.tangents.push_back({{0, 1, 0}, false});
            }
            s.uv = {{q.u0, q.v0}, {q.u1, q.v0}, {q.u1, q.v1}, {q.u0, q.v1}};
            s.triangles = {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2};
            shot_mesh = keel::add_model(shot_wall, part, {{"m", m}});
            if (q.kind.starts_with("tint")) {
                std::string v = q.kind == "tintb"   ? "(R=0,G=0,B=0,A=0)"
                                : q.kind == "tintr" ? "(R=0,G=1,B=1,A=1)"
                                : q.kind == "tintg" ? "(R=1,G=0,B=1,A=1)"
                                                    : "(R=1,G=1,B=0,A=1)";
                auto& s = part.sections[0];
                keel::Invoke(shot_mesh, "CreateMeshSection_LinearColor")
                    .set("SectionIndex", 0)
                    .set("Vertices", s.points)
                    .set("Triangles", s.triangles)
                    .set("Normals", s.normals)
                    .set("UV0", s.uv)
                    .set("Tangents", s.tangents)
                    .set("VertexColors", "(" + v + "," + v + "," + v + "," + v + ")")
                    .run();
                shot_mesh.call("SetMaterial", 0, m);
            }
            c.set("CaptureSource", q.kind == "normal" ? "SCS_Normal"
                                   : q.kind == "lit"  ? "SCS_FinalColorLDR"
                                                      : "SCS_BaseColor");
        }
        if (++shot_frame == 70) {
            auto i = q.file.find_last_of('/');
            keel::Invoke(keel::statics("KismetRenderingLibrary"), "ExportRenderTarget")
                .set("WorldContextObject", keel::world())
                .set("TextureRenderTarget", shot_target)
                .set("FilePath", q.file.substr(0, i))
                .set("Filename", q.file.substr(i + 1))
                .run();
            shots.erase(shots.begin());
            shot_frame = 0;
        }
    });
    keel::command("ortho",
        "ortho <file.png> x y z pitch yaw width [base|normal|lit] [depth]: photograph the world without perspective, "
        "bare colours by default",
        [](std::string a) {
            std::istringstream t(a);
            std::string file, kind = "base";
            Vector v;
            keel::Rotator r;
            float w = 200, d = 0;
            if (!(t >> file >> v.x >> v.y >> v.z >> r.pitch >> r.yaw >> w))
                return std::string("file x y z pitch yaw width");
            t >> kind >> d;
            auto e = keel::spawn(keel::class_of("SceneCapture2D"), keel::Transform(v));
            keel::Invoke(e, "K2_SetActorLocationAndRotation")
                .set("NewLocation", v)
                .set("NewRotation", r)
                .set("bTeleport", true)
                .run();
            auto target = keel::keep(keel::Invoke(keel::statics("KismetRenderingLibrary"), "CreateRenderTarget2D")
                    .set("WorldContextObject", keel::world())
                    .set("Width", 1600)
                    .set("Height", 1600)
                    .set("Format", "RTF_RGBA8")
                    .run()
                    .get<Object>());
            auto c = e.get<Object>("CaptureComponent2D");
            c.set("bCaptureEveryFrame", true);
            c.set("bAlwaysPersistRenderingState", true);
            c.set("ProjectionType", "Orthographic");
            c.set("OrthoWidth", w);
            if (d > 0) c.set("MaxViewDistanceOverride", d);
            c.set("TextureTarget", target);
            c.set("CaptureSource", kind == "normal" ? "SCS_Normal"
                                   : kind == "lit"  ? "SCS_FinalColorLDR"
                                                    : "SCS_BaseColor");
            keel::after(1.5, [=] {
                auto i = file.find_last_of('/');
                keel::Invoke(keel::statics("KismetRenderingLibrary"), "ExportRenderTarget")
                    .set("WorldContextObject", keel::world())
                    .set("TextureRenderTarget", target)
                    .set("FilePath", file.substr(0, i))
                    .set("Filename", file.substr(i + 1))
                    .run();
                if (e) e.call("K2_DestroyActor");
            });
            return std::string("ok");
        });
    keel::command("cinfo", "cinfo x y z: nearest container and its save component", [](std::string a) {
        Vector v;
        std::istringstream(a) >> v.x >> v.y >> v.z;
        auto c = nearest(v);
        if (!c) return std::string("none");
        auto w = c.call<Vector>("K2_GetActorLocation");
        auto p = c.get<Object>("VoyagePersistentActor");
        return f("%s at %.0f %.0f %.0f mobility %s persist %s/%s id %s", c.path().c_str(), w.x, w.y, w.z,
            c.get<Object>("RootComponent").get<std::string>("Mobility").c_str(),
            p.get<std::string>("bAlwaysPersist").c_str(), p.get<std::string>("bAlwaysPersistTransform").c_str(),
            p.get<std::string>("PersistentUniqueId").c_str());
    });
    keel::command(
        "cmove", "cmove x y z dx dy dz: move the nearest container, stopping at obstacles", [](std::string a) {
            Vector v, d;
            std::istringstream(a) >> v.x >> v.y >> v.z >> d.x >> d.y >> d.z;
            bool sweep = a.find("nosweep") == a.npos;
            auto c = nearest(v);
            if (!c) return std::string("none");
            for (auto s : keel::find_all("SceneComponent"))
                if (s.outer() == c) s.call("SetMobility", "Movable");
            auto p = c.get<Object>("VoyagePersistentActor");
            p.set("bAlwaysPersistTransform", true);
            p.set("bAlwaysPersist", true);
            auto w = c.call<Vector>("K2_GetActorLocation");
            auto r = c.call<keel::Rotator>("K2_GetActorRotation");
            bool ok = true;
            int n = (int)(dist({0, 0, 0}, d) / 20) + 1, i = 0;
            for (; i < n && ok; ++i) {
                auto b = c.call<Vector>("K2_GetActorLocation");
                ok = place(c, {w.x + d.x * (i + 1) / n, w.y + d.y * (i + 1) / n, w.z + d.z * (i + 1) / n}, r, sweep);
                if (dist(b, c.call<Vector>("K2_GetActorLocation")) < 1) break;
            }
            auto e = c.call<Vector>("K2_GetActorLocation");
            return f("%s now at %.0f %.0f %.0f after %d of %d steps", c.name().c_str(), e.x, e.y, e.z, i, n);
        });
    keel::command("box", "box x y z hx hy hz: actors whose origin is inside", [](std::string a) {
        Vector c, h;
        std::istringstream(a) >> c.x >> c.y >> c.z >> h.x >> h.y >> h.z;
        std::string s;
        for (auto o : keel::find_all("Actor")) {
            if (o.path().find("PersistentLevel") == std::string::npos) continue;
            auto r = o.has("RootComponent") ? o.get<Object>("RootComponent") : Object();
            if (!r) continue;
            auto w = r.call<Vector>("K2_GetComponentLocation");
            if (fabs(w.x - c.x) > h.x || fabs(w.y - c.y) > h.y || fabs(w.z - c.z) > h.z) continue;
            s += f("%.0f %.0f %.0f %s %s\n", w.x, w.y, w.z, o.cls().name().c_str(),
                o.is_a("StaticMeshActor")
                    ? o.get<Object>("StaticMeshComponent").get<Object>("StaticMesh").name().c_str()
                    : "");
        }
        return s;
    });
    keel::on_tick([](float dt) {
        if ((since += dt) > 1) {
            since = 0;
            remove_mobs();
        }
    });
    keel::command(
        "mobs", "mobs off|on: remove hostile creatures around the player (off = keep them removed)", [](std::string a) {
            if (!a.empty()) cull = a == "off";
            return (cull ? "removing mobs, " : "mobs allowed, ") + std::to_string(culled) + " removed so far";
        });
    keel::command("actors", "actors <class>: every placed actor of a class with position and size", [](std::string a) {
        std::string s;
        for (auto o : keel::find_all(a.c_str())) {
            if (o.path().find("PersistentLevel") == std::string::npos || !o.get<Object>("RootComponent")) continue;
            auto w = o.call<Vector>("K2_GetActorLocation");
            auto r = o.call<keel::Rotator>("K2_GetActorRotation");
            auto c = o.get<Object>("RootComponent");
            s += f("%.0f %.0f %.0f yaw %.0f  %s  %s\n", w.x, w.y, w.z, r.yaw, o.cls().name().c_str(),
                c.get<std::string>("Mobility").c_str());
        }
        return s;
    });
    keel::on_tick([](float) { protect(); });
    keel::command("god", "god on|off: the player cannot be hurt and never runs out of charge", [](std::string a) {
        god = a != "off";
        protect();
        return std::string(god ? "player cannot be hurt" : "player can be hurt");
    });
    keel::command("locs", "locs <filter>: known locations", [](std::string a) {
        auto sub = keel::find_first("VoyageLocatorSubsystem");
        auto k = keel::api->call_begin(sub.raw(), "FindNearByLocator");
        void* v;
        std::string out;
        auto p = keel::api->call_param_named(k, "Radius", &v);
        keel::detail::write(p, v, 2e7);
        keel::api->call_invoke(k);
        p = keel::api->call_param(k, -1, &v);
        auto t = keel::detail::read<std::string>(p, v);
        keel::api->call_end(k);
        if (t.size() < 50) return "raw: " + t;
        size_t i = 0;
        while ((i = t.find("(\"", i)) != t.npos) {
            size_t e = t.find('"', i + 2);
            auto id = t.substr(i + 2, e - i - 2);
            i = e;
            if (low(id).find(low(a)) == id.npos) continue;
            auto w = sub.call<Vector>("GetLocatorWorldLocation", id);
            out += f("%.0f %.0f %.0f  %s\n", w.x, w.y, w.z, id.c_str());
        }
        return out;
    });
    keel::command("ptr", "ptr <class>: object addresses", [](std::string a) {
        std::string s;
        for (auto o : keel::find_all(a.c_str())) s += f("%llx %s\n", (unsigned long long)o.raw().ptr, o.path().c_str());
        return s;
    });
    keel::command(
        "ray", "ray x y z x y z [again]: what a line meets first, also without a floor plan", [](std::string a) {
            std::istringstream t(a);
            keel::Vector p, q;
            if (!(t >> p.x >> p.y >> p.z >> q.x >> q.y >> q.z)) return std::string("six numbers");
            keel::Invoke v(keel::statics("KismetSystemLibrary"), "LineTraceSingle");
            v.set("WorldContextObject", keel::world())
                .set("Start", p)
                .set("End", q)
                .set("TraceChannel", "TraceTypeQuery1")
                .set("bTraceComplex", true);
            v.run();
            return v.get<bool>("ReturnValue") ? v.get<std::string>("OutHit") : std::string("nothing");
        });
    keel::command(
        "floor", "floor x0 x1 y0 y1 step top bottom: heights met from above, a row for every y", [](std::string a) {
            std::istringstream t(a);
            double x0, x1, y0, y1, d, z1, z0;
            if (!(t >> x0 >> x1 >> y0 >> y1 >> d >> z1 >> z0)) return std::string("seven numbers");
            std::string r;
            char b[40];
            for (double y = y0; y <= y1; y += d) {
                snprintf(b, sizeof b, "%.0f:", y);
                r += b;
                for (double x = x0; x <= x1; x += d) {
                    keel::Invoke v(keel::statics("KismetSystemLibrary"), "LineTraceSingle");
                    v.set("WorldContextObject", keel::world())
                        .set("Start", keel::Vector{x, y, z1})
                        .set("End", keel::Vector{x, y, z0})
                        .set("TraceChannel", "TraceTypeQuery1")
                        .set("bTraceComplex", true);
                    v.run();
                    if (v.get<bool>("ReturnValue")) {
                        auto h = v.get<std::string>("OutHit");
                        auto i = h.find("ImpactPoint=(");
                        auto z = h.find("Z=", i);
                        snprintf(b, sizeof b, "%6.0f", atof(h.c_str() + z + 2));
                        r += b;
                    } else
                        r += "     .";
                }
                r += "\n";
            }
            return r;
        });
    keel::command("meshes", "meshes a b c [tolerance]: loaded meshes of about this size, whichever way they are turned",
        [](std::string a) {
            std::istringstream t(a);
            double w[3], e = 3;
            if (!(t >> w[0] >> w[1] >> w[2])) return std::string("three sizes");
            t >> e;
            std::sort(w, w + 3);
            std::string r;
            for (auto& o : keel::find_all("StaticMesh")) {
                auto b = o.get<keel::Object>("BodySetup");
                keel::Invoke v(o, "GetBounds");
                v.run();
                struct B {
                    Vector mid, half;
                    double r;
                } q = v.get<B>();
                double h[3]{q.half.x * 2, q.half.y * 2, q.half.z * 2};
                std::sort(h, h + 3);
                if (fabs(h[0] - w[0]) < e && fabs(h[1] - w[1]) < e && fabs(h[2] - w[2]) < e)
                    r += f("%s  mid %.1f %.1f %.1f half %.1f %.1f %.1f\n", o.path().c_str(), q.mid.x, q.mid.y, q.mid.z,
                        q.half.x, q.half.y, q.half.z);
            }
            return r.empty() ? "none" : r;
        });
    keel::command("fast",
        "fast x y z [grow] [hide|show]: scenery pieces without objects whose bounds hold a point; hide or show the "
        "smallest",
        [](std::string a) {
            std::istringstream t(a);
            Vector p;
            double grow = 0;
            std::string w;
            if (!(t >> p.x >> p.y >> p.z)) return std::string("three numbers");
            if (t >> grow) t >> w;
            std::string r;
            void* best = nullptr;
            double size = 1e18;
            static void* hidden;
            struct Many {
                void** at;
                int n, max;
            };
            struct Bounds {
                Vector mid, half;
                double radius;
            };
            auto slot = [](void* o, int i) { return (*(void***)o)[i]; };
            if (w == "show") {
                if (!hidden) return std::string("nothing hidden");
                ((void (*)(void*, void*))slot(hidden, 13))(hidden, nullptr);
                hidden = nullptr;
                return std::string("shown");
            }
            MODULEINFO m{};
            GetModuleInformation(GetCurrentProcess(), GetModuleHandleW(nullptr), &m, sizeof m);
            auto code = [&](void* q) {
                return (char*)q >= (char*)m.lpBaseOfDll && (char*)q < (char*)m.lpBaseOfDll + m.SizeOfImage;
            };
            for (auto& c : keel::find_all("FastGeoContainer")) {
                auto base = (char*)c.raw().ptr;
                Many list = *(Many*)(base + 0x230);
                if (list.n <= 0 || list.n > 200000 || list.n > list.max || IsBadReadPtr(list.at, list.n * 8)) {
                    r += f("%s: no list (%d %d)\n", c.name().c_str(), list.n, list.max);
                    continue;
                }
                for (int i = 0; i < list.n; ++i) {
                    void* o = list.at[i];
                    if (IsBadReadPtr(o, 8) || !code(*(void**)o) || !code(slot(o, 17))) {
                        r += "bad piece\n";
                        break;
                    }
                    auto b = ((Bounds * (*)(void*)) slot(o, 17))(o);
                    if (IsBadReadPtr(b, sizeof *b)) {
                        r += "bad bounds\n";
                        break;
                    }
                    Vector d{p.x - b->mid.x, p.y - b->mid.y, p.z - b->mid.z};
                    if (fabs(d.x) > b->half.x + grow || fabs(d.y) > b->half.y + grow || fabs(d.z) > b->half.z + grow)
                        continue;
                    if (double v = b->half.x + b->half.y + b->half.z; v < size) size = v, best = o;
                    r += f("%s #%d  x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f drawn %d\n", c.name().c_str() + 17, i,
                        b->mid.x - b->half.x, b->mid.x + b->half.x, b->mid.y - b->half.y, b->mid.y + b->half.y,
                        b->mid.z - b->half.z, b->mid.z + b->half.z, ((void* (*)(void*))slot(o, 9))(o) != nullptr);
                }
            }
            if (w == "copies" && best) {
                auto full = (char*)best;
                for (int at = -0x100; at < 0x900; at += 8) {
                    Many q{};
                    if (IsBadReadPtr(full + at, 16)) continue;
                    q = *(Many*)(full + at);
                    if (q.n < 2 || q.n > 64 || q.max < q.n || q.max > 128 || ((uintptr_t)q.at & 7) ||
                        (uintptr_t)q.at < 0x10000 || IsBadReadPtr(q.at, q.n * 48))
                        continue;
                    auto v = (float*)q.at;
                    double len = v[0] * v[0] + v[1] * v[1] + v[2] * v[2] + v[3] * v[3];
                    if (fabs(len - 1) > .01) continue;
                    r += f("at %x: %d copies\n", at, q.n);
                    for (int i = 0; i < q.n; ++i, v += 12)
                        r += f("  turn %.4f %.4f %.4f %.4f  at %.2f %.2f %.2f  size %.3f %.3f %.3f\n", v[0], v[1], v[2],
                            v[3], v[4], v[5], v[6], v[8], v[9], v[10]);
                }
                struct T {
                    double q[4], t[4], s[4];
                };
                for (int at = -0x100; at < 0x200; at += 8) {
                    if (IsBadReadPtr(full + at, 96)) continue;
                    T x = *(T*)(full + at);
                    double len = x.q[0] * x.q[0] + x.q[1] * x.q[1] + x.q[2] * x.q[2] + x.q[3] * x.q[3];
                    if (fabs(len - 1) < 1e-6 && fabs(x.t[0]) < 1e7 && fabs(x.s[0]) > .01 && fabs(x.s[0]) < 100)
                        r += f("place at %x: turn %.4f %.4f %.4f %.4f  at %.2f %.2f %.2f  size %.3f %.3f %.3f\n", at,
                            x.q[0], x.q[1], x.q[2], x.q[3], x.t[0], x.t[1], x.t[2], x.s[0], x.s[1], x.s[2]);
                }
            }
            if (w == "hide" && best && !hidden) {
                hidden = best;
                ((void (*)(void*))slot(best, 12))(best);
                r += "hidden the smallest\n";
            }
            return r.empty() ? "nothing" : r;
        });
    keel::command("hour", "hour 0-24: set the time of day", [](std::string a) {
        for (auto o : keel::find_all("Ultra_Dynamic_Sky_C"))
            if (o.path().find("PersistentLevel") != std::string::npos) {
                o.set("Time of Day", atof(a.c_str()) * 100);
                return o.get<std::string>("Time of Day");
            }
        return std::string("no sky");
    });
    keel::command("tp", "tp x y z", [](std::string a) {
        Vector v;
        std::istringstream(a) >> v.x >> v.y >> v.z;
        auto p = keel::player_pawn();
        bool ok = p.call<bool>("K2_TeleportTo", v, keel::Rotator{});
        return std::string(ok ? "ok" : "refused");
    });
    static std::ofstream track;
    static Object track_mesh, track_ghost;
    // one line per frame: where the player, the second body, the drawn body and the picture are
    keel::on_tick([](float dt) {
        if (!track.is_open()) return;
        auto p = keel::player_pawn();
        auto pc = keel::player_controller();
        if (!p || !pc) return;
        keel::Invoke v(pc, "GetPlayerViewPoint");
        v.run();
        auto e = v.get<Vector>("Location");
        auto r = v.get<keel::Rotator>("Rotation"), q = p.call<keel::Rotator>("K2_GetActorRotation");
        auto b = p.call<Vector>("K2_GetActorLocation");
        if (!track_ghost || track_ghost.outer() != p)
            for (auto c : keel::find_all("CapsuleComponent"))
                if (c.outer() == p && c.name() == "CollisionCylinderPhysical") track_ghost = c;
        Vector g;
        if (track_ghost) g = track_ghost.call<Vector>("K2_GetComponentLocation");
        auto h = p.get<Object>("Mesh").call<Vector>("GetSocketLocation", "headSocket");
        auto ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
                .count();
        track << f("%lld %.3f body %.0f %.0f %.0f yaw %.0f second %.0f %.0f %.0f head %.0f %.0f %.0f eye %.0f %.0f "
                   "%.0f look %.0f %.0f %s\n",
                     (long long)ms, dt, b.x, b.y, b.z, q.yaw, g.x, g.y, g.z, h.x, h.y, h.z, e.x, e.y, e.z, r.pitch,
                     r.yaw, p.get<Object>("CharacterMovement").get<std::string>("MovementMode").c_str())
              << std::flush;
    });
    keel::command(
        "track", "track <file> | off: write down every frame where the player and the picture are", [](std::string a) {
            track.close();
            if (a != "off") track.open(a, std::ios::trunc);
            return std::string(track.is_open() ? "tracking" : "off");
        });
    keel::command("look", "look pitch yaw", [](std::string a) {
        keel::Rotator r;
        std::istringstream(a) >> r.pitch >> r.yaw;
        keel::player_pawn().get<Object>("Controller").call("SetControlRotation", r);
        return std::string("ok");
    });
    keel::command("near", "near <radius> [filter]: static meshes around the player", [](std::string a) {
        double r = 0;
        std::string flt;
        std::istringstream(a) >> r >> flt;
        flt = low(flt);
        auto me = keel::player_pawn().call<Vector>("K2_GetActorLocation");
        std::vector<std::pair<double, std::string>> o;
        for (auto c : keel::find_all("StaticMeshComponent")) {
            auto m = c.get<Object>("StaticMesh");
            if (!m) continue;
            auto n = m.name();
            if (low(n).find(flt) == n.npos && low(c.path()).find(flt) == std::string::npos) continue;
            auto w = c.call<Vector>("K2_GetComponentLocation");
            auto ow = c.outer();
            int inst = c.is_a("InstancedStaticMeshComponent") ? c.call<int>("GetInstanceCount") : 0;
            double d = dist(w, me);
            if (d > r && !inst) continue;
            auto rot = c.call<keel::Rotator>("K2_GetComponentRotation");
            o.push_back({d, f("%7.0f  %-44s %.0f %.0f %.0f yaw %.0f %s owner %s mob %s", d, n.c_str(), w.x, w.y, w.z,
                                rot.yaw, inst ? f("INSTANCES %d", inst).c_str() : "", ow.cls().name().c_str(),
                                c.get<std::string>("Mobility").c_str())});
        }
        std::sort(o.begin(), o.end());
        std::string s = std::to_string(o.size()) + " meshes\n";
        for (size_t i = 0; i < o.size() && i < 150; ++i) s += o[i].second + "\n";
        return s;
    });
    keel::command("count", "count <filter>: loaded meshes by name", [](std::string a) {
        std::map<std::string, std::pair<int, int>> m;
        for (auto c : keel::find_all("StaticMeshComponent")) {
            auto s = c.get<Object>("StaticMesh");
            if (!s) continue;
            auto n = s.name();
            if (low(n).find(low(a)) == n.npos) continue;
            auto& e = m[n];
            ++e.first;
            if (c.is_a("InstancedStaticMeshComponent")) e.second += c.call<int>("GetInstanceCount");
        }
        std::string s;
        for (auto& [n, c] : m) s += f("%4d components %5d instances  %s\n", c.first, c.second, n.c_str());
        return s;
    });
    keel::command("contenttest", "contenttest <item path> <skill path>: does the game treat them like its own",
        [](std::string a) {
            std::istringstream in(a);
            std::string ip, sp;
            in >> ip >> sp;
            auto item = keel::find(ip.c_str()), skill = keel::find(sp.c_str());
            if (!item || !skill) return std::string("not found");
            std::string s;
            auto pc = keel::player_controller();
            auto lib = keel::statics("VoyageGameplayBlueprintFunctionLibrary");
            auto in_list = [&](const std::vector<Object>& v, const Object& o) {
                return f(
                    "%d entries, ours %s", (int)v.size(), std::count(v.begin(), v.end(), o) ? "included" : "MISSING");
            };
            s += "GetAllSkills: " +
                 in_list(
                     keel::Invoke(lib, "GetAllSkills").set("bSort", true).run().get<std::vector<Object>>("OutSkills"),
                     skill) +
                 "\n";
            s += "GetPlayerSkills: " +
                 in_list(keel::Invoke(lib, "GetPlayerSkills")
                             .set("InController", pc)
                             .run()
                             .get<std::vector<Object>>("OutSkills"),
                     skill) +
                 "\n";
            s += "GetAllSkillUnlockItems: " +
                 in_list(keel::Invoke(lib, "GetAllSkillUnlockItems")
                             .set("InSkill", skill)
                             .run()
                             .get<std::vector<Object>>("OutItems"),
                     item) +
                 "\n";
            for (auto c : keel::find_all("VoyageBaseInventoryComponent")) {
                auto o = c.path();
                if (o.find("PersistentLevel") == o.npos) continue;
                auto own = c.call<Object>("GetOwner");
                if (!own) continue;
                auto n = own.cls().name();
                if (n.find("FirstPersonCharacter") == n.npos && n.find("PlayerState") == n.npos &&
                    n.find("PlayerController") == n.npos)
                    continue;
                s += c.name() + " (" + c.cls().name() + ") slots " + std::to_string(c.call<int>("GetTotalNumSlots")) +
                     " items " + std::to_string(c.call<int>("GetTotalNumItems")) + " can add " +
                     (c.call<bool>("CanAddItem", item) ? "yes" : "no") + " ours " +
                     std::to_string(c.call<int>("GetNumItems", item)) + "\n";
            }
            return s;
        });
    // Films with the engine's own screenshots, at a fixed time step: slow to make, perfectly smooth to watch.
    keel::command("film",
        "film <file> <frames per second> | at | off. Lines of the file: time x y z pitch yaw fov [1: jump here]",
        [](std::string a) { return film(a); });
    keel::command("cam", "cam x y z pitch yaw [exposure] | off: look from anywhere", [](std::string a) {
        static Object cam;
        auto pc = keel::player_controller();
        auto view = [&](Object o) {
            keel::Invoke(pc, "SetViewTargetWithBlend").set("NewViewTarget", o).set("BlendTime", 0.0).run();
        };
        if (a == "off") {
            view(keel::player_pawn());
            if (cam) cam.call("K2_DestroyActor");
            cam = {};
            return std::string("ok");
        }
        Vector v;
        keel::Rotator r;
        float e = 0;
        std::istringstream in(a);
        in >> v.x >> v.y >> v.z >> r.pitch >> r.yaw >> e;
        if (!cam) cam = keel::spawn(keel::class_of("CameraActor"), keel::Transform(v));
        keel::Invoke(cam, "K2_SetActorLocationAndRotation")
            .set("NewLocation", v)
            .set("NewRotation", r)
            .set("bTeleport", true)
            .run();
        auto c = cam.get<Object>("CameraComponent");
        if (e)
            c.set("PostProcessSettings", f("(bOverride_AutoExposureBias=True,AutoExposureBias=%.1f,bOverride_"
                                           "AutoExposureMinBrightness=True,AutoExposureMinBrightness=0.02,bOverride_"
                                           "AutoExposureMaxBrightness=True,AutoExposureMaxBrightness=0.05)",
                                             e));
        view(cam);
        return std::string("ok");
    });
    keel::command(
        "geo", "geo x0 x1 y0 y1 z0 z1 [filter]: world bounds of every mesh piece touching a box", [](std::string a) {
            double q[6];
            std::string flt;
            std::istringstream in(a);
            for (auto& x : q) in >> x;
            in >> flt;
            flt = low(flt);
            std::string out;
            int n = 0;
            for (auto c : keel::find_all("StaticMeshComponent")) {
                if (!c || c.path().find("PersistentLevel") == std::string::npos) continue;
                auto m = c.get<Object>("StaticMesh");
                if (!m || low(m.name()).find(flt) == std::string::npos) continue;
                keel::Invoke b(c, "GetLocalBounds");
                b.run();
                Vector e[2] = {b.get<Vector>("Min"), b.get<Vector>("Max")};
                bool ins = c.is_a("InstancedStaticMeshComponent");
                int cnt = ins ? c.call<int>("GetInstanceCount") : 1;
                for (int i = 0; i < cnt; ++i) {
                    keel::Transform t = ins ? keel::Invoke(c, "GetInstanceTransform")
                                                  .set("InstanceIndex", i)
                                                  .set("bWorldSpace", true)
                                                  .run()
                                                  .get<keel::Transform>("OutInstanceTransform")
                                            : c.call<keel::Transform>("K2_GetComponentToWorld");
                    Vector lo{1e18, 1e18, 1e18}, hi{-1e18, -1e18, -1e18};
                    struct {
                        double x, y, z, w;
                    } R{t.quat[0], t.quat[1], t.quat[2], t.quat[3]};
                    for (int k = 0; k < 8; ++k) {
                        Vector p{e[k & 1].x * t.scale.x, e[k >> 1 & 1].y * t.scale.y, e[k >> 2].z * t.scale.z};
                        Vector u{2 * (R.y * p.z - R.z * p.y), 2 * (R.z * p.x - R.x * p.z), 2 * (R.x * p.y - R.y * p.x)};
                        Vector w{p.x + R.w * u.x + R.y * u.z - R.z * u.y + t.pos.x,
                            p.y + R.w * u.y + R.z * u.x - R.x * u.z + t.pos.y,
                            p.z + R.w * u.z + R.x * u.y - R.y * u.x + t.pos.z};
                        lo = {std::min(lo.x, w.x), std::min(lo.y, w.y), std::min(lo.z, w.z)};
                        hi = {std::max(hi.x, w.x), std::max(hi.y, w.y), std::max(hi.z, w.z)};
                    }
                    if (hi.x < q[0] || lo.x > q[1] || hi.y < q[2] || lo.y > q[3] || hi.z < q[4] || lo.z > q[5])
                        continue;
                    ++n;
                    out += f("%-46s x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f  %s\n", m.name().c_str(), lo.x, hi.x, lo.y,
                        hi.y, lo.z, hi.z, c.outer().cls().name().c_str());
                }
            }
            return std::to_string(n) + " pieces\n" + out;
        });
    keel::command("text", "text <object> <property>: the whole value", [](std::string a) {
        std::istringstream in(a);
        std::string o, p;
        in >> o;
        std::getline(in >> std::ws, p);
        auto x = keel::find(o.c_str());
        if (!x) x = keel::find_first(o.c_str());
        return x ? x.get<std::string>(p.c_str()) : std::string("not found");
    });
    keel::command("ui", "ui <class> x y scale <key>|<text> or ui off: put one of the game's key hints on the screen",
        [](std::string a) {
            static std::vector<Object> all;
            if (a == "off") {
                for (auto& w : all)
                    if (w) w.call("RemoveFromParent");
                all.clear();
                return std::string("ok");
            }
            std::istringstream in(a);
            std::string c, t;
            double x, y, z;
            in >> c >> x >> y >> z;
            std::getline(in >> std::ws, t);
            auto cls = keel::class_of(c.c_str());
            if (!cls) return std::string("no class");
            auto w = keel::Invoke(keel::statics("WidgetBlueprintLibrary"), "Create")
                         .set("WorldContextObject", keel::world())
                         .set("WidgetType", cls)
                         .set("OwningPlayer", keel::player_controller())
                         .run()
                         .get<Object>();
            if (!w) return std::string("not created");
            if (w.has("InputAction")) {
                auto ia = keel::find("/Game/Game/Input/Vehicle/Actions/IAV_VehicleExit.IAV_VehicleExit");
                for (auto& o : keel::find_all("InputAction"))
                    if (!ia && o.name() == "IAV_VehicleExit") ia = o;
                if (!ia) return std::string("no action");
                w.set("InputAction", ia);
            }
            w.call("AddToViewport", 50);
            keel::Invoke(w, "SetPositionInViewport")
                .set("Position", keel::Vector2{x, y})
                .set("bRemoveDPIScale", false)
                .run();
            w.call("SetRenderScale", keel::Vector2{z, z});
            all.push_back(w);
            auto cut = t.find('|');
            for (auto [n, v] : {std::pair{"PrimaryKeyTB", t.substr(0, cut)}, {"DescriptionTB", t.substr(cut + 1)}})
                if (w.has(n))
                    if (auto b = w.get<Object>(n)) b.call("SetText", v);
            return w.path();
        });
    keel::command("mats", "mats <filter>: material instances whose parent or name matches, with their parameter names",
        [](std::string a) {
            std::string s;
            for (auto m : keel::find_all("MaterialInstanceConstant")) {
                auto p = m.get<Object>("Parent");
                if (!p || (low(p.name()).find(low(a)) == std::string::npos &&
                              low(m.name()).find(low(a)) == std::string::npos))
                    continue;
                s += m.path() + " < " + p.name() + ":";
                for (auto k : {"TextureParameterValues", "VectorParameterValues", "ScalarParameterValues"}) {
                    auto t = m.get<std::string>(k);
                    for (size_t i = 0; (i = t.find("(Name=\"", i)) != t.npos;) {
                        auto e = t.find('"', i + 7);
                        s += " " + t.substr(i + 7, e - i - 7);
                        if (k[0] != 'T') {
                            auto v = t.find("ParameterValue=", e), w = t.find(",Expr", e);
                            if (v != t.npos && w != t.npos && w > v) s += t.substr(v + 14, w - v - 14);
                        }
                        i = e;
                    }
                }
                s += "\n";
            }
            return s;
        });
    keel::command("at", "at <class>: name, position, yaw and mobility of every actor of a class", [](std::string a) {
        std::string s;
        char b[200];
        for (auto o : keel::find_all(a.c_str())) {
            auto r = o.get<Object>("RootComponent");
            if (!r) continue;
            auto p = o.call<keel::Vector>("K2_GetActorLocation");
            auto q = o.call<keel::Rotator>("K2_GetActorRotation");
            snprintf(b, sizeof b, " %.1f %.1f %.1f %.1f ", p.x, p.y, p.z, q.yaw);
            s += o.name() + b + r.get<std::string>("Mobility") + "\n";
        }
        return s;
    });
    keel::command("plainmats", "materials whose instances use ordinary (not virtual) textures", [](std::string) {
        std::map<std::string, std::set<std::string>> r;
        for (auto m : keel::find_all("MaterialInstanceConstant")) {
            auto p = m;
            for (int i = 0; i < 9 && p && p.is_a("MaterialInstance"); ++i) p = p.get<Object>("Parent");
            if (!p) continue;
            auto t = m.get<std::string>("TextureParameterValues");
            for (size_t i = 0; (i = t.find("(Name=\"", i)) != t.npos;) {
                auto e = t.find('"', i + 7), n = i + 7;
                i = e;
                auto a = t.find("Texture2D'", e), b = t.find('\'', a + 10), next = t.find("(Name=", e);
                if (a == t.npos || a > next) continue;
                auto x = keel::find(t.substr(a + 10, b - a - 10).c_str());
                if (!x) continue;
                r[p.path()].insert(t.substr(n, e - n) + (x.get<bool>("VirtualTextureStreaming") ? "[VT]" : ""));
            }
        }
        std::string s;
        for (auto& [k, v] : r) {
            bool vt = false;
            std::string l;
            for (auto& q : v) l += " " + q, vt |= q.ends_with("[VT]");
            s += (vt ? "VT " : "OK ") + k + " |" + l + "\n";
        }
        return s;
    });
}
