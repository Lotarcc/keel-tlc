# How C++ mods work

What to know before you write more than a few lines. Every function is in the [SDK reference](sdk-reference.md).

A C++ mod is a DLL with the name of its folder. `KEEL_MOD { ... }` runs once when it is loaded. There you say what you want to
be called for; the rest happens in those callbacks.

```cpp
#include <keel/world.hpp>

KEEL_MOD {
    // whenever something changes the player's health, hunger and the like through this function
    keel::hook_after("VoyageSurvivalComponent.ChangeAttributeValue", [](keel::Call& c) {
        keel::log(c.get<std::string>("InType") + " " + c.get<std::string>("Amount"));
    });
}
```

A DLL can do anything its player can do. People trust you with that, so publish your source and take no more than you need.

## What is there when

| Moment | What you can use |
|---|---|
| `KEEL_MOD` | the engine and its classes; usually **no world and no player** yet |
| `on_world` | a world has changed, also into and out of the main menu; the player comes later |
| `on_ready` | the player is in the world: the place to build things. Also after the mod was reloaded |
| `on_tick`, `on_draw` | every frame, in the main menu, too: check `keel::player()` first. `on_tick` and timers also run [while the game is paused](sdk-reference.md#events) |
| `on_unload` | the mod is being switched off or reloaded. **Not** when the game closes |

Classes of the game itself (`BP_Something_C`) exist only once something loads them. A hook may name a class that is not there
yet; it takes effect when it comes. `keel::class_of` cannot wait: load the class with `keel::load("/Game/.../BP_X.BP_X_C")`.

## Objects are handles

`keel::Object` does not own anything and does not keep anything alive. The engine destroys objects whenever it likes: on a map
change, when the player walks away, when another mod removes them. The handle notices.

```cpp
static keel::Object lamp; // may be kept for as long as you like

KEEL_MOD {
    keel::on_tick([](float) {
        if (!lamp) return; // was never there, or is gone
        lamp.call("SetIntensity", 5.0);
    });
}
```

- `if (lamp)` is the check. Using a dead one throws a `keel::Error`; it does not crash.
- `keel::own(object)` destroys an actor, component or widget together with your mod. `make_actor`, `add_component`,
  `add_model`, `KeyHint` and `SoundLoop` do that by themselves.
- `keel::keep(object)` keeps an asset loaded. `load`, `material` and `picture` do that by themselves.
- Never keep a raw pointer over a frame.

## Properties and functions

Names are those of the engine, and a type must fit what is really there. In these samples `player` is `keel::player()`.

```cpp
auto movement = player.pawn.get<keel::Object>("CharacterMovement");
double speed = movement.get<double>("MaxWalkSpeed"); // a float there, converted
movement.set("MaxWalkSpeed", speed * 2);

auto turn = player.pawn.call<keel::Rotator>("K2_GetActorRotation");     // arguments in order
keel::Invoke f(player.controller, "GetPlayerViewPoint");                // named, and several results
f.run();
auto eyes = f.get<keel::Vector>("Location");
double height = f.get<double>("Location.Z");                            // into a struct
auto mode = movement.get<std::string>("MovementMode");                  // enums by name: "MOVE_Walking"
```

`get<std::string>` works for every type and gives the value as text. Good for looking, slow for every frame.

To find out what exists, ask the running game: `keelctl class VoyageCharacter` lists properties and functions,
`keelctl info <object>` their values. The engine's own classes are in Epic's documentation; the functions you can call are
the ones marked there as `UFUNCTION`.

## Mistakes and crashes

- A mistake (a wrong name, a wrong type, a dead object) throws `keel::Error`. The callback ends, the reason is in `keel.log`
  with your mod's name, the game goes on. Ten within 30 seconds stop the mod.
- `keel::attempt([] { ... })` does the same for a part, so that the rest still runs.
- A crash (a null pointer) stops your mod and usually not the game. If the game dies all the same, your mod is off at the
  next start.

Do not catch crashes yourself, and do not hide mistakes with `catch (...)`.

## Hooks

```cpp
keel::hook("VoyageDestructibleObjectComponent.TakeDamage",
    [](keel::Call& c) { // before
        c.set("Damage", c.get<double>("Damage") * 2);
        // c.skip() would leave the original out; then set_result() says what it returns
    },
    [](keel::Call& c) { // after
        keel::log("it answered " + std::to_string(c.result<float>()));
    });
```

- `"Class.Function"` hits every object of the class and of those made from it, unless they have a version of their own.
- Only functions the engine knows by name can be hooked. If a native function calls another one directly, no hook sees it.
  Test early whether yours is called at all.
- Between mods, a lower `priority` sees the call first. Change what you need and leave the rest; use `skip()` rarely, because
  other mods may count on the function.
- `keelctl hooks` shows all hooks, and `keelctl conflicts` where mods meet.

## The game thread

All callbacks run on the game's main thread, one after another. No locks are needed, but the game waits for you. Only
`log` and `post` may be called from another thread:

```cpp
#include <keel/keel.hpp>
#include <thread>

static std::thread worker;

KEEL_MOD {
    worker = std::thread([] {
        std::string answer = "42"; // something slow that does not touch the game
        keel::post([answer] { keel::notify("The answer is " + answer); });
    });
    keel::on_unload([] { worker.join(); }); // no thread may be left when the DLL goes
}
```

## Unloading

The player can switch your mod off at any time, and you will reload it a hundred times while you work.

By itself, Keel takes out callbacks, timers, hooks and commands, destroys what is `own`ed and lets go of what is kept. Give
back the rest yourself: properties you changed, a view you took, a thread, a file.

```cpp
#include <keel/world.hpp>

static double was;

KEEL_MOD {
    keel::on_ready([] {
        auto movement = keel::player().pawn.get<keel::Object>("CharacterMovement");
        if (!was) was = movement.get<double>("MaxWalkSpeed");
        movement.set("MaxWalkSpeed", was * 1.5);
    });
    keel::on_unload([] {
        if (auto p = keel::player())
            p.pawn.get<keel::Object>("CharacterMovement").set("MaxWalkSpeed", was);
    });
}
```

`on_unload` callbacks run in reverse order. `remember` and `recall` carry a text over a reload. Do not call into the engine
from destructors of static variables: when the game closes, they run after the engine is gone.

## Speed

At 60 frames per second there are 16 ms for everything, and the game needs most of them. `keelctl perf` shows what each mod
takes. A mod that waits for something should stay below 0.05 ms.

- Reading a property and calling a small function are cheap. A hundred in a frame are fine, ten thousand are not.
- `find_all`, `find_first` and `find` go through all objects of the game. Not every frame: once a second, or in `on_world`.
- `load`, `picture` and `Model::load` stop the game for a moment. Do them once, best while the main menu is up.
- `get<std::string>` and passing structs as text are slow.
- Do not send what did not change: moving a hundred parts costs, so remember where they are.
- `keel::every(1, ...)` is enough for most checks.

## Talking to other mods

```cpp
#include <keel/keel.hpp>

struct LampApi { // both mods have this struct. It may only grow at its end, with a higher version
    void (*set_all)(bool on);
};
static const LampApi mine{[](bool on) { keel::log(on ? "lamps on" : "lamps off"); }};

KEEL_MOD {
    keel::provide("LampKit", 1, &mine); // the one mod
    if (auto lamps = keel::request<LampApi>("LampKit", 1)) lamps->set_all(true); // the other one
}
```

Ask with `request` each time you need it, because the other mod can be switched off meanwhile. If you cannot do without it,
write `requires` into [mod.ini](mod-ini.md). Do not pass `std::string` or other C++ classes, and do not let exceptions out:
the two DLLs may come from different compilers.

## Rules of the house

- Leave the player's saves in order: read [Saves](saves.md) before you place, move or store anything.
- Let the player choose the keys: use [settings](settings.md).
- Do not write into the game's files, and into no folder but `keel::data_dir()`.
- If your mod goes online, say so on its page and make it a setting that is off.
