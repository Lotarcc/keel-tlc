# Settings

List what the player can change in `settings.ini`, and you are done: the game's **MODS** menu, Keel Manager and `keelctl`
make a page from it. It works the same for C++ and Lua mods.

```ini
[speed.travel]
type = number
default = 600
min = 100
max = 2000
step = 50
name = Travel speed
about = Centimetres per second.
group = Speed

[keys.use]
type = key
default = E
name = Use
```

The name in brackets is what your code asks for. Give it a dot, `group.setting`: it then is stored under `[group]` in the
player's file. Never rename a setting after the release, or the player's choice is lost.

## Types

| `type` | The value | More entries |
|---|---|---|
| `toggle` | `true` or `false` | |
| `number` | `600`, `0.5` | `min`, `max`, `step` |
| `choice` | one of the choices | `choices = cab, outside` |
| `key` | a key by Unreal's name | |
| `color` | `#ffd080`, or `#ffd08080` with transparency | |
| `text` | one line of anything | |

Entries for all of them:

| Entry | What it means |
|---|---|
| `default` | What counts until the player changes it. It must fit the type. |
| `name` | What the player reads. |
| `about` | One sentence more: the unit, or what happens. |
| `group` | A heading that puts settings together. |
| `restart = true` | Only takes effect at the next start; the player is told. |

Common key names: `A` to `Z`, `Zero` to `Nine`, `SpaceBar`, `Enter`, `Tab`, `LeftShift`, `LeftControl`, `LeftAlt`, `Up`,
`Down`, `F1` to `F12`, `LeftMouseButton`, `RightMouseButton`, `MiddleMouseButton`, `MouseScrollUp`, `MouseScrollDown`.

## Reading them in C++

`Setting` and `Key` always have the current value. There is nothing to do when the player changes something.

```cpp
#include <keel/input.hpp>
#include <keel/kit.hpp>

static keel::Setting<double> speed{"speed.travel", 600}; // the second value counts if settings.ini is missing
static keel::Setting<bool> assist{"options.assist", true};
static keel::Key use{"keys.use", "E"};
static double travelled;

KEEL_MOD {
    keel::on_tick([](float dt) {
        if (use.down()) travelled += speed * dt * (assist ? 0.5 : 1);
    });
    // only needed for work that takes a moment, such as building something again
    keel::on_config([] { keel::log("the settings changed"); });
}
```

In [Lua](lua.md) it is `keel.config("speed.travel")`.

`speed.set(800)` changes a setting for good, as if the player had done it. Do that only when the player asked for it, for
example with a key.

## Where the values come from

Later ones win:

1. `default` in `settings.ini`
2. `config.ini` in the mod's folder: values you ship that are not meant for a settings page, such as positions
3. `keel\config\<Mod>.ini`: what the player chose

The third file is the player's. It is outside of your mod, so an update never overwrites it. It only holds what differs
from your defaults, so a better default in a new version reaches everybody who did not choose something else.

The [SettingsDemo](../../examples/SettingsDemo) example has one of each type.
