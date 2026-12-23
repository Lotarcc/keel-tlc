// Puts a lantern on the ground where the player looks. Shows: a model from the mod's folder, the game's own materials in
// a new colour, a light, and cleaning up (there is nothing to write for it: what the SDK makes goes with the mod).
#include <keel/input.hpp>
#include <keel/kit.hpp>
#include <keel/model.hpp>
#include <keel/world.hpp>

static keel::Key place_key{"keys.place", "F10"};
static keel::Setting<keel::Color> colour{"light.colour", keel::Color{1, 0.67f, 0.35f, 1}};
static keel::Setting<double> brightness{"light.brightness", 8};
static keel::Object lantern, light, glass;

static void shine() { // again after every change of the settings
    if (!light) return;
    light.call("SetIntensity", brightness.get());
    light.call("SetLightColor", colour.get(), true);
    keel::set_material(glass, {{"Color", colour.get()}, {"emission", brightness > 0 ? 5 : 0}});
}
static void build(const keel::Transform& at) {
    // Reading the file and the materials takes a moment, so it is done once and kept.
    static const auto model = keel::Model::load("model/lantern.obj");
    static const auto metal = keel::material("/Game/AssetSets/CoreModularPieces/Walkways_and_Supports/Materials/"
                                             "MI_Walkway_RailingA_Moving.MI_Walkway_RailingA_Moving",
        {{"ColorTint", keel::hex("#c08a2a")}, {"RoughnessLevel", 0.7}});
    if (!glass) glass = keel::material("/Game/External/BigStarStation/Materials/MI_LightEmissive.MI_LightEmissive");

    lantern = keel::make_actor(at);
    keel::add_model(lantern, model.part("lantern"), {{"metal", metal}, {"glass", glass}});
    light = keel::add_component(lantern, "PointLightComponent", keel::Transform({0, 0, 24}));
    light.call("SetIntensityUnits", "Candelas");
    light.call("SetAttenuationRadius", 1200.0);
    shine();
}

KEEL_MOD {
    keel::on_tick([](float) {
        if (!place_key.pressed()) return;
        auto p = keel::player();
        if (!p) return;
        keel::destroy(lantern); // gone already? Then this does nothing
        auto hit = p.aim(800);
        if (!hit) return;
        // its front to the player
        build({hit.point, p.look.yaw + 180});
    });
    keel::on_config(shine);
}
