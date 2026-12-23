#include <keel/input.hpp>
#include <keel/kit.hpp>
#include <keel/world.hpp>

static keel::Key where{"keys.where", "F7"};
static keel::Setting<double> seconds{"message.seconds", 4};

// Runs once when the mod is loaded, usually long before the player is in the world.
KEEL_MOD {
    keel::log("hello from @NAME@");

    keel::on_tick([](float) { // every frame
        if (!where.pressed()) return;
        auto player = keel::player();
        if (!player) return; // the main menu
        auto at = keel::location(player.pawn);
        char text[100];
        snprintf(text, sizeof text, "You are at %.0f, %.0f, %.0f", at.x, at.y, at.z);
        keel::notify(text, (float)seconds.get());
    });
}
