// Names whatever is in the middle of the picture. Shows: the player's eyes, a trace, reading properties.
#include <keel/input.hpp>
#include <keel/kit.hpp>
#include <keel/world.hpp>

static keel::Key ask{"keys.ask", "F9"};
static keel::Setting<double> reach{"look.reach", 1000};

static std::string describe(const keel::Hit& hit) {
    char away[40];
    snprintf(away, sizeof away, " (%.1f m)", hit.distance / 100);
    // much of the scenery is drawn without objects
    if (!hit.component) return std::string("scenery") + away;
    std::string s = (hit.actor ? hit.actor.cls().name() : hit.component.name()) + away;
    if (hit.component.is_a("StaticMeshComponent"))
        if (auto mesh = hit.component.get<keel::Object>("StaticMesh")) s += ", mesh " + mesh.name();
    return s;
}

KEEL_MOD {
    keel::on_tick([](float) {
        if (!ask.pressed()) return;
        auto hit = keel::player().aim(reach);
        keel::notify(hit ? describe(hit) : "nothing in reach");
        if (hit.component) keel::log(hit.component.path());
    });
}
