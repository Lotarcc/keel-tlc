// Every kind of setting. Change them on the settings page while the game runs: the text on the screen follows at once.
#include <keel/input.hpp>
#include <keel/kit.hpp>

// The fallbacks only count if settings.ini is missing.
static keel::Setting<bool> show{"text.show", true};
static keel::Setting<std::string> words{"text.words", "Hello"};
static keel::Setting<keel::Color> colour{"text.colour", keel::Color{}};
static keel::Setting<double> size{"text.size", 1.5};
static keel::Setting<std::string> corner{"text.corner", "top left"};
static keel::Key hide{"keys.hide", "F8"};

KEEL_MOD {
    keel::on_tick([](float) {
        // set() is for good, as if the player had moved the switch
        if (hide.pressed()) show.set(!show);
    });
    keel::on_draw([](const keel::Canvas& c) {
        if (!show) return;
        float u = c.height / 1080.f, x = 40 * u, y = 40 * u; // as large on every screen
        if (corner.get() == "top right") x = c.width - 500 * u;
        if (corner.get() == "bottom left") y = c.height - 120 * u;
        c.text(words, x, y, colour, (float)size * u);
    });
    // Only for work that takes longer, such as building something again. Setting and Key need no help.
    keel::on_config([] { keel::log("the settings changed"); });
}
