# SDK reference

Everything in the C++ headers, with a small example each. [How C++ mods work](native-mods.md) explains the ideas behind it.

| Header | What is in it |
|---|---|
| [`keel/keel.hpp`](#the-basics-keelhpp) | the mod itself, objects, hooks, events, settings, saves, drawing |
| [`keel/math.hpp`](#math-mathhpp) | vectors, turns, transforms |
| [`keel/world.hpp`](#the-world-worldhpp) | places, moving, spawning, traces, the player |
| [`keel/ground.hpp`](#ground-groundhpp) | floors that only your mod has, and players who save on them |
| [`keel/input.hpp`](#input-inputhpp) | keys, the mouse, taking the controls |
| [`keel/kit.hpp`](#the-kit-kithpp) | settings with a type, colours, materials, sounds |
| [`keel/hints.hpp`](#key-hints-hintshpp) | key hints in the game's own look |
| [`keel/model.hpp`](#models-modelhpp) | models and pictures from the mod's folder |
| `keel/keel_api.h` | the same interface in C, see [What stays compatible](compatibility-promise.md) |
| `keel/version.h` | `KEEL_VERSION` and its parts, `KEEL_VER(0, 9, 0)` to compare with `KEEL_VERSION_NUMBER` |

They are header-only and include what they need. All names are in `keel`, those of `math.hpp` in `keel::math`. Everything but
`math.hpp`, `log` and `post` belongs on the game thread. Mistakes throw `keel::Error`.

In the samples, `player` is `keel::player()`, `lamp` and `door` are actors, `dt` is the length of a frame, and `using namespace
keel::math` is in force.

## The basics: keel.hpp

### The mod

| | |
|---|---|
| `KEEL_MOD { ... }` | Runs once when the mod is loaded. Exactly one per mod. |
| `KEEL_UNLOAD { ... }` | Runs before it is switched off or reloaded, before the `on_unload` callbacks. Optional. |
| `on_unload(f)` | The same as a function; the last one registered runs first. |
| `keel::api`, `keel::self` | The C table and your mod in it, for the few things without a wrapper. |
| `Error` | What all functions throw. `what()` is the reason. |
| `attempt(f)` | Runs `f`; a mistake in it is logged and does not go further. False if there was one. |

```cpp
KEEL_MOD {
    keel::log("here I am");
    keel::on_unload([] { keel::log("gone"); });
}
```

### Telling the player and yourself

| | |
|---|---|
| `log(text)`, `warn(text)` | A line in `keel.log`. Any thread. |
| `notify(text, seconds = 4)` | A short message on the screen. |

```cpp
keel::log("found " + std::to_string(3) + " lamps");
keel::notify("The door is locked", 3);
```

### Values

| | |
|---|---|
| `Vector{x, y, z}` | A place, a direction or a size, in centimetres. |
| `Vector2{x, y}` | The same on the screen. |
| `Rotator{pitch, yaw, roll}` | A turn, in degrees. |
| `Transform(pos, yaw = 0, scale = {1, 1, 1})` | Place, turn and size. With `math.hpp`: `math::transform`. |
| `Color{r, g, b, a}` | Linear, 0 to 1. With `kit.hpp`: `hex("#d08020")`. |

### Objects

| | |
|---|---|
| `Object` | A checked handle to anything in the engine. Empty and dead ones are `false`. |
| `o.get<T>("Name")` | Reads a property. `T`: `bool`, numbers, enums, `std::string` (any type, as text), `Object`, `std::vector<T>`, or a struct like `Vector`. `"Struct.Member"` works. |
| `o.set("Name", value)` | Writes one. Numbers are converted; enums and structs may be text. |
| `o.call<R>("Function", args...)` | Calls a function with the arguments in order. |
| `o.has("Name")` | Is there such a property? |
| `o.is_a("Class")` | Is it of this class, or of one made from it? |
| `o.name()`, `o.path()` | Its name; its full path. |
| `o.cls()`, `o.outer()` | Its class; what it is part of. |
| `o.raw()` | The handle for the C table. |

```cpp
if (lamp && lamp.has("Tags")) keel::log(lamp.get<std::string>("Tags"));
auto root = lamp.get<keel::Object>("RootComponent");
auto x = root.get<double>("RelativeLocation.X");
lamp.set("InitialLifeSpan", 10);
bool hidden = lamp.call<bool>("IsHidden");
if (root.is_a("StaticMeshComponent")) keel::log(root.cls().name() + " in " + root.outer().path());
```

### Calls with names

`Invoke` is for functions with many parameters or several results. What you do not set is zero, **not** the default the engine
shows in its documentation. `run` may be repeated.

| | |
|---|---|
| `Invoke f(object, "Function")` | Prepares a call. |
| `f.set("Param", value)` | Sets a parameter; can be chained. |
| `f.run()` | Calls it. Throws once the object is gone. |
| `f.get<T>("Param")` | Reads a result; without a name the return value. |

```cpp
keel::Invoke bounds(lamp, "GetActorBounds");
bounds.set("bOnlyCollidingComponents", true).run();
auto half = bounds.get<keel::Vector>("BoxExtent");
```

### Finding things

| | |
|---|---|
| `find("/Game/Map.Map:Path")` | One object by its full path. |
| `find_first("Class")` | The first living one of a class. |
| `find_all("Class")` | All of them. Slow: not every frame. |
| `load("/Game/Dir/Name.Name")` | Loads an asset, or a Blueprint class with `_C` at the end, and keeps it loaded. |
| `class_of("Class")` | The class itself, by name. Empty if it is not loaded. |
| `statics("Library")` | The object to call a function library on. |
| `components(actor, "Class")` | The components of an actor. |
| `world()` | The world now. Empty while one is loading. |
| `player_pawn()`, `player_controller()` | The body and the controls of the player. See also `player()`. |

```cpp
for (auto& light : keel::components(lamp, "PointLightComponent")) light.call("SetIntensity", 5.0);
auto seconds = keel::statics("GameplayStatics").call<double>("GetTimeSeconds", keel::world());
auto battery = keel::find_first("VoyageItemConsumable");
```

### Making things and keeping them

| | |
|---|---|
| `spawn(cls, transform)` | Makes an actor. It stays when your mod goes; usually you want `make_actor`. |
| `own(object)` | Destroys an actor, component or widget together with the mod. |
| `keep(object)` | Keeps an asset loaded until the mod goes. |

```cpp
auto light = keel::own(keel::spawn(keel::class_of("PointLight"), keel::Transform({0, 0, 300})));
```

### Hooks

| | |
|---|---|
| `hook("Class.Function", before, after = {})` | Calls you before and after a function of the engine. |
| `hook_after("Class.Function", after)` | Only after. |
| `c.self()` | Whose function it is. |
| `c.get<T>("Param")`, `c.set("Param", value)` | Reads and changes a parameter. |
| `c.result<T>()`, `c.set_result(value)` | The same with what it returns. |
| `c.skip()`, `c.skipped()` | Leaves the original out (before only); did somebody? |

```cpp
keel::hook("VoyageDestructibleObjectComponent.TakeDamage", [](keel::Call& c) {
    c.set("Damage", c.get<double>("Damage") / 2); // everything holds twice as long
});
```

### Events

Each returns a number that `remove(id)` takes back.

| | |
|---|---|
| `on_tick(f)` | Every frame, with its length in seconds. |
| `on_ready(f)` | Once for each world, as soon as the player is in it. |
| `on_world(f)` | The world has changed; `f` gets the new one, or an empty object. |
| `on_config(f)` | The player has changed a setting. |
| `on_draw(f)` | Every frame, to draw on the screen. |
| `on_key(code, f, modifiers = 0)` | A key by Windows' number, or `KEEL_KEY_WHEEL_UP` and `KEEL_KEY_WHEEL_DOWN`; with `KEEL_MOD_CTRL`, `KEEL_MOD_SHIFT`, `KEEL_MOD_ALT`. For keys the player can choose: [`Key`](#input-inputhpp). |
| `after(seconds, f)`, `next_frame(f)` | Once, later. |
| `every(seconds, f)` | Again and again. |
| `post(f)` | From another thread: runs `f` on the game thread. |
| `command("name", "help", f)` | A command for `keelctl`, in [developer mode](debugging.md#developer-mode). |
| `remove(id)` | Ends any of them. |

```cpp
auto id = keel::every(1, [] { keel::log("tick"); });
keel::after(10, [id] { keel::remove(id); });
keel::on_key(VK_F6, [] { keel::notify("Ctrl+F6"); }, KEEL_MOD_CTRL);
keel::command("add", "add <a> <b>", [](std::string a) { return "you said " + a; });
```

`on_tick` and the timers also run while the game is paused, for example in the pause menu. If yours should not, ask first:

```cpp
keel::every(1, [] {
    auto world = keel::world();
    if (!world || keel::statics("GameplayStatics").call<bool>("IsGamePaused", world)) return;
    keel::log("a second of the game");
});
```

### Drawing

`on_draw` gives you a `Canvas`. All numbers are pixels of the real screen, so multiply with `height / 1080`.

| | |
|---|---|
| `c.width`, `c.height` | The size of the screen. |
| `c.text(text, x, y, color, scale)` | |
| `c.rect(x, y, w, h, color)` | |
| `c.image(texture, x, y, w, h, tint)` | Any texture or render target. |

```cpp
keel::on_draw([](const keel::Canvas& c) {
    float u = c.height / 1080.f;
    c.rect(20 * u, 20 * u, 300 * u, 40 * u, {0, 0, 0, 0.6f});
    c.text("Depth: 12 m", 30 * u, 28 * u, {1, 0.8f, 0.4f, 1}, u);
});
```

### Settings and files

| | |
|---|---|
| `config("key", fallback)` | A setting as text. `Setting<T>` is more comfortable. |
| `config_num`, `config_bool` | As a number; as yes or no. |
| `set_config("key", value)` | Changes it for good, as the settings page does. |
| `mod_dir()` | The mod's folder. An update replaces it. |
| `data_dir()` | A folder for files you write. Updates keep it. |
| `remember("key", text)`, `recall("key")` | Survives a reload of the mod, not a restart of the game. |

```cpp
double speed = keel::config_num("speed.travel", 600) * (keel::config_bool("speed.half", false) ? 0.5 : 1);
keel::remember("visits", std::to_string(atoi(keel::recall("visits").c_str()) + 1));
```

### Saving

| | |
|---|---|
| `before_save(f)` | The game was asked to save. |
| `on_save_write(f)` | The last moment before it reads where the player is. |
| `after_save(f)` | It is done. |

See [Saves](saves.md) for an example.

### Other mods

| | |
|---|---|
| `mod_running("Id")` | Is it there and running? |
| `mod_version("Id")` | Its version, or nothing. |
| `provide("Name", version, &table)` | Offers a struct of functions. |
| `request<T>("Name", min_version = 1)` | Gets one, or a null pointer. Ask each time. |

```cpp
if (keel::mod_running("DockCrane")) keel::log("with crane " + keel::mod_version("DockCrane"));
```

[Talking to other mods](native-mods.md#talking-to-other-mods) has the whole example.

## Math: math.hpp

Works without the game, on any thread. `x` is forward, `y` right, `z` up.

| | |
|---|---|
| `+ - * /`, `+=`, `-=` | For vectors: `a + b`, `a * 2`, `-a`. |
| `dot(a, b)`, `cross(a, b)` | |
| `length(v)`, `distance(a, b)` | |
| `normal(v)` | The same direction, 1 long. |
| `lerp(a, b, k)` | Between two numbers, vectors or turns: 0 is `a`, 1 is `b`. |
| `smooth(k)` | 0 to 1 with a gentle start and end. |
| `approach(now, goal, step)` | Goes towards a goal by at most one step. |
| `wrap_angle(degrees)` | Into -180 to 180. `wrap_angle(b - a)` is the short way round. |
| `rotate(v, rotator)` | From an object's directions to the world's. |
| `unrotate(v, rotator)` | And back. |
| `forward(r)`, `right(r)`, `up(r)` | The directions of a turn. |
| `look_at(from, to)` | The turn that looks from one point at another. |
| `transform(pos, rotator, scale)` | A `Transform` from its parts. |
| `apply(transform, point)` | Where a point of a thing ends up. |
| `turn_about(pos, axis, degrees)` | At a place, turned about any axis: hinges, wheels, levers. |
| `between(from, to, modelled = 100)` | Stretches a part between two points: ropes. |
| `PI`, `RAD` | `degrees * RAD` are radians. |

```cpp
auto at = keel::location(door) + rotate({0, 50, 100}, keel::rotation(door)); // half a metre to its right, 1 m up
auto seen_from_door = unrotate(player.eyes - keel::location(door), keel::rotation(door));
bool in_front = seen_from_door.x > 0 && length(seen_from_door) < 200;
static double open;
open = approach(open, in_front ? 1 : 0, dt / 0.5);
keel::place(keel::root(lamp), transform(at, {0, 90 * smooth(open), 0}));
```

## The world: world.hpp

### Places

These take actors and components alike.

| | |
|---|---|
| `location(o)`, `rotation(o)` | Where it is, in the world. |
| `move_to(o, pos)`, `move_to(o, pos, turn, sweep = false)` | Puts it there. With `sweep` it stops at the first thing in the way. |
| `place(component, transform)` | Moves a component relative to what it hangs on. |
| `teleport(actor, pos, turn)` | Only to where it fits; false if there is no room. For the player. |
| `make_movable(o)` | Scenery is fixed unless you say this once. |
| `root(o)` | The component everything else of an actor hangs on. |

```cpp
keel::move_to(lamp, keel::location(player.pawn) + keel::Vector{0, 0, 200});
if (!keel::teleport(player.pawn, {667000, 221000, 1500})) keel::notify("No room there");
```

### Making and removing

What these make goes away with your mod.

| | |
|---|---|
| `make_actor(transform)` | An empty actor that can move, to hang things on. |
| `make_actor(cls, transform, prepare = {})` | One of a class. `prepare` can set values before it starts to live. |
| `add_component(actor, "Class", transform = {}, parent = {})` | Adds a component. |
| `attach(child, parent, "Socket", rule)` | Hangs a component or actor on another one. `rule` is `"KeepRelative"`, `"KeepWorld"` or `"SnapToTarget"`. |
| `destroy(o)` | An actor, component or widget. Does nothing if it is gone already. |

```cpp
auto post = keel::make_actor(transform(player.eyes + player.forward() * 200));
auto bulb = keel::add_component(post, "PointLightComponent", keel::Transform({0, 0, 50}));
keel::attach(post, player.pawn, "", "KeepWorld"); // comes along from now on
keel::after(30, [post] { keel::destroy(post); });
```

### What is in the way

| | |
|---|---|
| `trace_line(from, to, options = {})` | What a line meets first. |
| `trace_sphere(from, to, radius, options = {})` | What a ball meets. |
| `trace_box(from, to, half, turn = {}, options = {})` | What a box meets. `half`: from the middle to its sides. |
| `overlap(middle, radius, "Class", ignore)` | The actors that touch a ball. |
| `overlap(middle, half, turn, "Class", ignore)` | Or a box. |

They return a `Hit`, which is `false` if there was nothing:

| | |
|---|---|
| `found`, `distance` | Was there something, and how far from the start? |
| `point`, `normal` | Where on its surface, and which way that faces. |
| `stop` | Where the middle of the ball or box was then. |
| `actor`, `component` | What it was. Much scenery is drawn without objects: then both are empty. |
| `inside` | It started inside of something. |

And take `TraceOptions`:

| | |
|---|---|
| `ignore` | Actors to look through. |
| `channel` | `"TraceTypeQuery1"`: what blocks the view. `"TraceTypeQuery2"`: what blocks a camera. |
| `profile` | A collision profile instead: `"Pawn"`, `"BlockAllDynamic"`. |
| `exact` | Against the visible triangles. Slower. |

```cpp
auto at = keel::location(lamp);
auto ground = keel::trace_line(at, at - keel::Vector{0, 0, 1000}, {.ignore = {lamp}});
if (ground && ground.normal.z > 0.7) keel::move_to(lamp, ground.point); // not on a steep slope
for (auto& who : keel::overlap(at, 300, "Character", {player.pawn})) keel::log(who.name() + " is close");
```

### The player

`player()` tells how things are at this moment. In the main menu it is `false`.

| | |
|---|---|
| `p.pawn`, `p.controller` | The body and the controls. |
| `p.eyes`, `p.look` | Where the picture is taken from, and in which direction. |
| `p.forward()` | That direction as a vector. |
| `p.aim(reach = 300, options = {})` | What is in the middle of the picture. |
| `p.turn(rotator)` | Turns the view. |

```cpp
if (auto hit = player.aim(500); hit && hit.actor == door) keel::notify("A door");
```

## Ground: ground.hpp

| | |
|---|---|
| `keep_on(Ground)` | Whoever saves on this ground is back on it after loading. [How it works](saves.md#floors-that-only-your-mod-has). |
| `Ground.name` | Goes into saves. Never change it, and do not use one that another mod may have. |
| `Ground.frame` | Where the ground is, as a `Frame`. Empty while nobody can stand on it. |
| `Ground.spot` | Gets the middle of the player's body in that frame. Returns where to put them after loading, or nothing. |
| `Ground.leave` | Puts the player where the game has a floor without your mod. |
| `Ground.back` | They are back after loading. May be left out. |
| `Frame{origin, turn}`, `frame_of(o)` | A place and how it is turned. `in(pos)` and `out(pos)` convert from and to the world. |

## Input: input.hpp

| | |
|---|---|
| `Key k{"setting", "Default"}` | A key the player can choose. Make it a static variable. |
| `k.down()` | Is held now. Never for the mouse wheel, which only has `pressed()`. |
| `k.pressed()`, `k.released()` | In exactly this frame: ask in `on_tick`. |
| `k.name()` | The key in use, for hints. |
| `mouse_delta()` | How far the mouse moved in this frame. |
| `InputLock` | Takes the player's controls until it is destroyed or the mod ends. `Move`, `Look`, `Act`, or `All`. |

```cpp
static keel::Key ride{"keys.ride", "E"}, faster{"keys.fast", "LeftShift"};
static std::optional<keel::InputLock> lock;
if (ride.pressed()) {
    if (lock)
        lock.reset(); // everything back
    else
        lock.emplace(keel::InputLock::Move | keel::InputLock::Act);
}
double speed = faster.down() ? 2.5 : 1;
```

## The kit: kit.hpp

### Settings

| | |
|---|---|
| `Setting<T> s{"key", fallback}` | Always the current value. `T`: `bool`, `double`, `float`, `int`, `std::string`, `Color`. |
| `s`, `s.get()`, `s->member` | Reads it. Use `get()` where the type is not clear, as in `s.get() == "cab"`. |
| `s.set(value)` | Changes it for good. |

```cpp
static keel::Setting<double> speed{"speed.travel", 600};
static keel::Setting<std::string> view{"camera.view", "cab"};
double way = speed * dt;
if (view.get() == "outside") way *= 2;
```

### Colours, materials, sounds

| | |
|---|---|
| `hex("#d08020")`, `parse_hex(text)` | A colour as pickers show it. The second returns nothing for something else. |
| `material(path or object, {{"Name", value}, ...})` | Your own version of a material. Values are numbers, colours and textures. Make it once and share it. |
| `set_material(m, {{"Name", value}, ...})` | Changes one later. |
| `play(sound, pos, volume = 1, pitch = 1)` | A sound at a place. |
| `play(sound, volume = 1, pitch = 1)` | A sound in the player's ears. |
| `SoundLoop loop{sound, actor}` | A sound that hangs on something. |
| `loop.set(volume, pitch = 1)`, `loop.stop()` | How loud and how high, as often as you like. 0 fades it out. |
| `loop.component()` | The audio component, for the rest. |

```cpp
static auto glow = keel::material(
    "/Game/External/BigStarStation/Materials/MI_LightEmissive.MI_LightEmissive", {{"Color", keel::hex("#ffd59e")}});
keel::set_material(glow, {{"emission", 5}});

static keel::SoundLoop horn{
    keel::load("/Game/Audio/SFX/World/Systems/Sys_Horn/SW_Sys_Horn_01_Loop_Main.SW_Sys_Horn_01_Loop_Main"), lamp};
static keel::Key honk{"keys.horn", "H"};
horn.set(honk.down() ? 0.8 : 0);
```

## Key hints: hints.hpp

White key caps with a label, made of the game's own widgets. Positions are for a screen 1080 high.

| | |
|---|---|
| `KeyHint h{KeyHint::Prompt}` | The label below, placed by its middle. `KeyHint::Row`: the label on the right, placed by its left end. |
| `h.show(x, y, "Label", "E", "F")` | Up to two keys. Call it as often as you like. |
| `h.hide()`, `h.remove()` | Out of sight; gone. |
| `screen_scale()` | From those positions to pixels. |
| `key_picture("SpaceBar")` | The game's picture of a key, if it has one. |

```cpp
static keel::KeyHint hint{keel::KeyHint::Prompt};
static keel::Key use{"keys.use", "E"};
if (player.aim(200).actor == door)
    hint.show(960, 620, "Open the door", use.name());
else
    hint.hide();
```

## Models: model.hpp

| | |
|---|---|
| `Model::load("model/x.obj")` | Reads a model from the mod's folder. `Model::Blender` as the second argument for files exported from there. |
| `Model::parse(text)` | The same from a text. |
| `m.part("name")`, `m.parts` | One object of the file; all of them. `Model::Part` has `name`, `pivot` and its `sections`. |
| `add_model(actor, part, materials = {}, at = {}, collision = false)` | Shows a part on an actor. |
| `picture("textures/x.png")` | A picture from the mod's folder as a texture. |

```cpp
static const auto model = keel::Model::load("model/crate.obj", keel::Model::Blender);
auto actor = keel::make_actor(keel::Transform(player.eyes));
keel::add_model(actor, model.part("crate"), {{"sign", keel::material("/Game/X/M_Sign.M_Sign")}});
```

[Models and looks](models-and-looks.md) explains how to make them fit in.

## Raw code

For what no function of the engine reaches, in the C table:

| | |
|---|---|
| `keel::api->find_pattern("48 8B ?? 05")` | An address in the game's code, if the bytes are there exactly once. |
| `keel::api->detour(keel::self, address, replacement, &original)` | Replaces a function. It may be called from any thread. |

These break with nearly every update of the game. Check what you got, and let your mod do without it.
