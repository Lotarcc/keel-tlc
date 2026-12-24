# Saves

Many hours of somebody's life are in a save. A mod that breaks it does more harm than a crash.

## What happens to your things

| Your mod | In the save |
|---|---|
| adds an item in a content file | The item is saved by its name. If the player saves **without** the mod, it is gone from the save. |
| adds a skill | It is saved by its name. In our tests it stayed, also after saving without the mod. |
| edits an existing thing | Nothing: the edit is made anew at each start. |
| spawns an actor (`make_actor`, `spawn`) | Nothing: it disappears with the world. Build it again in `on_ready`. |
| moves something of the game | Depends on the thing. Most scenery goes back to its place after loading. |
| moves the player | The player is saved where they are at that moment. See [Floors that only your mod has](#floors-that-only-your-mod-has). |

So a mod that only adds actors and changes values is easy to take out again. One that adds items is not: say so on its page.

## Keeping something of your own

Do not write into the game's saves. Write files into `keel::data_dir()`; updates of the mod keep them.

```cpp
#include <keel/world.hpp>
#include <filesystem>
#include <fstream>

static std::filesystem::path file() { // data_dir() is UTF-8
    return std::filesystem::path(std::u8string((const char8_t*)keel::data_dir().c_str())) / "lamp.txt";
}
KEEL_MOD {
    keel::after_save([] { // together with the game, so that both tell the same story
        if (auto p = keel::player()) {
            auto at = keel::location(p.pawn);
            std::ofstream(file()) << at.x << ' ' << at.y << ' ' << at.z;
        }
    });
    keel::on_ready([] {
        keel::Vector at;
        if (std::ifstream(file()) >> at.x >> at.y >> at.z) keel::log("the last save was at x " + std::to_string(at.x));
    });
}
```

Mind that the player has several saves and loads old ones. A file like this one knows nothing of that, so it must not matter
much when it does not fit the save that was loaded.

`remember` is only for reloading the mod while the game runs. It is gone after a restart.

## Floors that only your mod has

The player may stand on something that your mod made: a deck, a cab, a room. While a save opens it is not there yet, and
without your mod it never is. `keep_on` takes care of both: for the moment of saving the player stands somewhere the game knows,
and after loading they are back as soon as your floor is.

```cpp
#include <keel/ground.hpp>

static keel::Object deck; // an actor this mod made, empty until it stands

KEEL_MOD {
    keel::keep_on({.name = "my-deck", // goes into saves: never change it
        .frame = [] { return deck ? std::optional(keel::frame_of(deck)) : std::nullopt; },
        .spot = // is the player on it, and where should they be after loading?
        [](const keel::Object&, keel::Vector at) {
            bool on = std::abs(at.x) < 500 && std::abs(at.y) < 300 && at.z > 0 && at.z < 400;
            return on ? std::optional(at) : std::nullopt;
        },
        .leave = [](const keel::Object& body) { return keel::teleport(body, {667000, 221000, 1500}); }});
}
```

The place is counted from the frame, so your floor may move. Whoever walks away before it is there is left alone. The note about
the place is a tag on the player; the game ignores it, also without your mod.

For things other than the player there are the events themselves:

- `before_save`: the game was asked to save. Good for finishing something.
- `on_save_write`: the last moment before it reads where the player is.
- `after_save`: it is done.

## When your mod is reloaded or switched off

Everything you made with `make_actor`, `add_component` or `own` goes away then. If the player has built on it, plugged cables into
it or stands on it, that would tear it all down. So let it stay, and take it over when your mod is back:

```cpp
#include <keel/world.hpp>

static keel::Object deck;
static const std::vector<std::string> mark{"MyDeck"};

KEEL_MOD {
    keel::on_unload([] { keel::leave_everything(); }); // or leave_behind(thing) for a single one
    keel::on_ready([] {
        for (auto& a : keel::find_all("StaticMeshActor"))
            if (a.call<bool>("ActorHasTag", mark[0])) deck = a; // still there from before the reload
        if (deck) return;
        deck = keel::make_actor(keel::Transform({667000, 221000, 1500}));
        deck.set("Tags", mark);
    });
}
```

It needs Keel 0.9.2, so say `keel = 0.9.2` in your `mod.ini`. What stays is gone after the next load, like every actor of a mod.

## While you work on a mod

- Use a save you can lose. Keel makes [copies](../players/saves.md) at the start of the game when something changed, but only a
  few of them.
- Add `-saveddirsuffix=Test` to the game's launch options in Steam: the game then uses other settings and saves, in
  `%LOCALAPPDATA%\Voyage\Saved_Test`, and leaves your real ones alone.
- Try these before you publish: save with the mod, load without it, save again, load with it. Look at what is missing.

## What to tell your players

One sentence on the mod's page is enough, for example: "You can remove this mod at any time", or "If you save without this mod,
the batteries it added are gone."
