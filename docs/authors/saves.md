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
| moves the player | The player is saved where they are at that moment. |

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

## Stepping aside while the game saves

Your mod may hold the player or a thing in a place where it cannot be after loading, because your mod may not be there then.
Put it back for the moment of saving:

```cpp
#include <keel/world.hpp>

static bool riding;            // the player sits in something this mod made
static keel::Vector safe, was; // a place that is there without the mod

KEEL_MOD {
    keel::on_save_write([] { // the last moment before the game reads where the player is
        if (!riding) return;
        auto pawn = keel::player().pawn;
        was = keel::location(pawn);
        keel::move_to(pawn, safe);
    });
    keel::after_save([] {
        if (riding) keel::move_to(keel::player().pawn, was);
    });
}
```

- `before_save`: the game was asked to save. Good for finishing something.
- `on_save_write`: the last moment before it reads where the player is.
- `after_save`: it is done.

## While you work on a mod

- Use a save you can lose. Keel makes [copies](../players/saves.md) at the start of the game when something changed, but only a
  few of them.
- Add `-saveddirsuffix=Test` to the game's launch options in Steam: the game then uses other settings and saves, in
  `%LOCALAPPDATA%\Voyage\Saved_Test`, and leaves your real ones alone.
- Try these before you publish: save with the mod, load without it, save again, load with it. Look at what is missing.

## What to tell your players

One sentence on the mod's page is enough, for example: "You can remove this mod at any time", or "If you save without this mod,
the batteries it added are gone."
