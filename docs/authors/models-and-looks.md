# Models and looks

Things of your own that look as if they belonged there. No Unreal project is needed: the model is an `.obj` file, the paint is
the game's own. The [Lantern](../../examples/Lantern) example has all of it in 50 lines.

## A model

```cpp
#include <keel/kit.hpp>
#include <keel/model.hpp>
#include <keel/world.hpp>

static void build(keel::Vector at) {
    static const auto crate = keel::Model::load("model/crate.obj", keel::Model::Blender);
    static const auto steel = keel::material("/Game/AssetSets/CoreModularPieces/Walkways_and_Supports/Materials/"
                                             "MI_Walkway_RailingA_Moving.MI_Walkway_RailingA_Moving",
        {{"ColorTint", keel::hex("#c08a2a")}});
    auto actor = keel::make_actor(keel::Transform(at));
    keel::add_model(actor, crate.part("crate"), {{"steel", steel}});
}
KEEL_MOD {
    keel::on_ready([] { build(keel::player().eyes); });
}
```

Put the file into a folder of the mod and name that folder in `CMakeLists.txt`: `keel_add_mod(... ASSETS model)`.

### From Blender

1. Work in metres. What points along **+X** will look forward in the game.
2. Give each thing that moves by itself its own object, and each kind of paint its own material. The names are what you ask
   for: `part("lid")`, `{"steel", ...}`.
3. Apply all transforms.
4. **File, Export, Wavefront (.obj)** with **Forward Axis Y**, **Up Axis Z**, and with normals, UV coordinates and materials
   switched on. The `.mtl` file is not needed.
5. Load it with `keel::Model::Blender` as the second argument.

The export keeps the points where they are in the scene, so a part turns around the scene's origin, not its own. For parts
that turn, model them around the origin and place them with a `Transform`.

### From other programs

Without the second argument the file is taken as the game sees it: centimetres, x forward, y right, z up, v of the texture
coordinates pointing down. If a thing looks turned inside out, the corners of its faces go round the wrong way: reverse them.

### Moving parts

`add_model` returns a component. `place` moves it relative to its actor, and `keel::math` has what you need for it.

```cpp
#include <keel/world.hpp>

static keel::Object lid;
static double open, goal = 1;

static void swing(float dt) {
    using namespace keel::math;
    double next = approach(open, goal, dt / 0.8); // 0.8 seconds for the whole way
    if (next == open || !lid) return;             // nothing changed, so nothing to send
    open = next;
    // a hinge at the back, 40 cm up, around the y axis
    keel::place(lid, turn_about({-30, 0, 40}, {0, 1, 0}, -70 * smooth(open)));
}
KEEL_MOD { keel::on_tick(swing); }
```

`between(a, b)` stretches a part from one point to another: ropes, cables, pistons.

## Paint

**Use the game's materials.** They are why its things look alike: the same worn steel in different tints, dirt in the same
places, the right answer to light. `keel::material(path, values)` makes a version of one that you can tint.

A good start for painted metal is `MI_Walkway_RailingA_Moving` from the sample above. It is meant for things that move, so the
stains stay on the part.

| Value | What it does |
|---|---|
| `ColorTint` | the paint |
| `DirtColor` | the colour of the dirt |
| `Metallic` | 0 paint, 1 bare metal |
| `RoughnessLevel` | higher is duller |
| `MaskTiling`, `WorldAlignedMaskMultiplier`, `WorldAlignedMaskPower` | size, amount and hardness of the stains |

It takes its pattern from one sheet of 4 x 4 metres which nearly all steelwork of the game shares. It repeats sideways only. From
the top, v 0.02 to 0.60 is paint, 0.61 to 0.75 grooves with scuffed edges, 0.76 to 0.87 bare metal, 0.98 to 1.0 a row of bolts.
Lay out your texture coordinates in that scale, one unit for 4 metres, and your thing gets the same size of wear as the railing
next to it.

For things that glow: `/Game/External/BigStarStation/Materials/MI_LightEmissive.MI_LightEmissive` with `Color` and `emission`.
For glass: `/Game/AssetSets/Doors/MI_Door_Glass_01.MI_Door_Glass_01`.

To find others, look at something you like with the [WhatIsThat](../../examples/WhatIsThat) example, take the path from
`keel.log`, and read its materials with `keelctl call <path> GetMaterial ElementIndex=0` (this needs
[developer mode](debugging.md#developer-mode)). `keelctl info <material>` shows the values it has. A value it does not have is
ignored without a word.

## Pictures

`keel::picture("textures/sign.png")` reads a picture from the mod's folder. It has no smaller versions of itself, so it
flickers from afar: fine for screens and signs, not for walls. Most of the game's materials only accept its own kind of
textures and stay black or grey with a picture. One that takes ordinary ones is
`/Game/External/Securitycameras/Materials/M_SciFi_01.M_SciFi_01`:

```cpp
auto sign = keel::material("/Game/External/Securitycameras/Materials/M_SciFi_01.M_SciFi_01",
    {{"BaseColor", keel::picture("textures/sign.png")}});
```

## Light

```cpp
auto bulb = keel::add_component(lamp, "PointLightComponent", keel::Transform({0, 0, 50}));
bulb.call("SetIntensityUnits", "Candelas");
bulb.call("SetIntensity", 8.0);
bulb.call("SetAttenuationRadius", 1200.0); // no light behind this distance
bulb.call("SetLightColor", keel::hex("#ffd59e"), true);
bulb.call("SetCastShadows", false); // shadows are the expensive part
```

## Standing on it

`add_model(actor, part, materials, at, true)` gives the model the collision of its triangles. For floors and walls, invisible
boxes are cheaper and safer:

```cpp
auto floor = keel::add_component(lamp, "BoxComponent", keel::Transform({0, 0, 10}));
floor.call("SetBoxExtent", keel::Vector{100, 60, 2}, false);
floor.call("SetCollisionProfileName", "BlockAll", false);
```

## Things of the game

Spawn the game's own blueprints with `keel::make_actor(keel::load("/Game/.../BP_X.BP_X_C"), at)`. They bring their behaviour
along, which may count on things that are not there. Some read their values only once, at the start: set those in the third
argument, which runs just before that.

What you spawn like this is **not** in the player's save. See [Saves](saves.md).

## Whose work is it?

Load the game's assets from the game, as above. Never put its files, or pictures and models taken out of it, into your
download: they belong to the developer.
