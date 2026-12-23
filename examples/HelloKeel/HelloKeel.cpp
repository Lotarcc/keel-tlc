// A first look at the SDK: log, settings, events, a key and commands.
#include <keel/world.hpp>
#include <windows.h>

static float seconds;

static std::string where_am_i() {
    auto p = keel::player();
    if (!p) return "no player yet";
    auto at = keel::location(p.pawn);
    char b[256];
    snprintf(b, sizeof b, "%s at %.0f %.0f %.0f", p.pawn.cls().name().c_str(), at.x, at.y, at.z);
    return b;
}

KEEL_MOD {
    // Values kept with remember() are still there when the DLL is built again and reloaded into the running game.
    int reloads = atoi(keel::recall("reloads").c_str());
    keel::remember("reloads", std::to_string(reloads + 1));
    keel::log("loaded, reload number " + std::to_string(reloads) + ", greeting: " + keel::config("hello.greeting"));

    keel::on_tick([](float dt) { seconds += dt; });
    keel::on_ready([] { keel::log("you are in: " + where_am_i()); });
    keel::on_config([] { keel::log("settings changed, greeting: " + keel::config("hello.greeting")); });

    // Ctrl+F6 in the game, or "keelctl where_am_i" from a terminal
    keel::on_key(VK_F6, [] { keel::notify(where_am_i()); }, KEEL_MOD_CTRL);
    keel::command("where_am_i", "where the player is", [](std::string) { return where_am_i(); });
    keel::command("uptime", "seconds since this version of the mod was loaded",
        [](std::string) { return std::to_string(seconds); });
}
