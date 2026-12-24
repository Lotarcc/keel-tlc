# Lua mods

A Lua mod is a folder with a text file `main.lua` in it. There is nothing to install and nothing to build: save the file, and
the running game has the new version.

- [The first script](#the-first-script)
- [Objects of the game](#objects-of-the-game)
- [Hooks](#hooks)
- [Keys, settings and commands](#keys-settings-and-commands)
- [Time](#time)
- [Making things](#making-things)
- [Keeping values](#keeping-values)
- [More than one file](#more-than-one-file)
- [When something is wrong](#when-something-is-wrong)
- [Reference](#reference)
- [Coming from UE4SS](#coming-from-ue4ss)
- [Limits, and what they protect](#limits-and-what-they-protect)

You need to know a little Lua. If you do not, the first chapters of [Programming in Lua](https://www.lua.org/pil/contents.html)
are enough. Keel has Lua 5.4.

## The first script

Make a folder `Voyage\Binaries\Win64\keel\mods\MyMod` in the game's folder. Put a [`mod.ini`](mod-ini.md) into it:

```ini
[mod]
name = My mod
version = 0.1.0
```

and a `main.lua`:

```lua
keel.on_ready(function()
    keel.notify("Hello from Lua")
end)

keel.on_key("F8", function()
    local player = keel.player()
    if not player then return end -- in the main menu there is none
    local at = player:K2_GetActorLocation()
    keel.log("you are at", at.X, at.Y, at.Z)
end)
```

Start the game and load a save: the message appears. Press F8 and look into `keel\keel.log`. Now change the text, save the file
and look at the game: Keel notices every changed `.lua` file of a mod and starts the mod again.

`main.lua` runs from top to bottom once, when the mod is loaded. That is often before there is a world, so it mostly says *when*
something shall happen. `on_ready` calls you as soon as the player is in the world, and again in every new world.

The example [HelloLua](../../examples/HelloLua) shows the most important things in one short mod.

## Objects of the game

Everything in the game is an *object* of a *class*: the player, a lamp, a menu, a texture.

```lua
local hud = keel.find_first("BP_VoyageIngameHud_C") -- the first one of a class
local lights = keel.find_all("PointLight")          -- all of them; slow, so not in every frame
local menu = keel.find("/Game/Dir/Thing.Thing")     -- by its full path
local player = keel.player()
```

Each of them can be `nil` (for `find_all`: an empty list) when there is no such thing now.

Properties have a dot, functions a colon:

```lua
local player = keel.player()
local speed = player.CharacterMovement.MaxWalkSpeed
player.CharacterMovement.MaxWalkSpeed = speed * 2
player:K2_DestroyActor()
```

To see what a class has, ask the running game with [keelctl](debugging.md#the-command-line): `keelctl class PointLight`, or
`keelctl info PointLight` for the values too.

### Values

| In the game | In Lua |
|---|---|
| whole number, number with a point | number |
| yes or no | `true`, `false` |
| text, name | string. A text is read as the player sees it, in their language. |
| choice (enum) | its name as a string: `"Movable"`. Writing also takes the number. |
| struct | a table with the names of its members: `{X = 1, Y = 2, Z = 3}` |
| list (array) | a list: `{1, 2, 3}` |
| object, class | an object, or `nil` for none |
| reference to an asset that may not be loaded (soft) | its path as a string, or `nil` |
| map, set and other rare types | the engine's own notation as a string |

Reading a struct or a list gives you **a copy**. Changing the copy changes nothing in the game; write it back:

```lua
local component = keel.find_first("PointLightComponent")
local at = component.RelativeLocation
at.Z = at.Z + 50
component.RelativeLocation = at        -- now it counts
component.RelativeLocation = { Z = 50 } -- or only a part: X and Y stay as they are
```

A list is always written as a whole.

Setting a property only changes the number in memory. Where the engine has a function for the same thing, call that:
`light:SetIntensity(500)` also tells the renderer, `light.Intensity = 500` does not.

### Calling functions

Arguments come in the function's order. What you leave out at the end is empty: 0, `false`, `""`, no object.

```lua
local light = keel.find_first("PointLightComponent")
light:SetLightColor({ R = 1, G = 0.5, B = 0.1, A = 1 }, true)
```

For functions with many parameters, give one table with their names:

```lua
local light = keel.find_first("PointLightComponent")
light:SetLightColor { NewLightColor = { R = 1, A = 1 }, bSRGB = true }
```

So if the only argument is itself a table, give its name too, or Keel takes its members for the names of parameters:

```lua
local ahead = keel.statics("KismetMathLibrary"):GetForwardVector { InRot = { Yaw = 90 } }
```

Some functions have more than one result, which the engine calls *out* parameters. You get the return value first, then those in
their order:

```lua
local where, turned = keel.controller():GetPlayerViewPoint()
keel.log(where.X, turned.Yaw)
```

An out parameter is also in the list of arguments. Write `nil` in its place if more arguments follow:

```lua
-- K2_SetActorLocation(NewLocation, bSweep, out SweepHitResult, bTeleport) -> bool
local moved, hit = keel.player():K2_SetActorLocation({ X = 0, Y = 0, Z = 500 }, false, nil, true)
```

Functions that belong to no object are in *libraries*. `keel.statics` gives you one:

```lua
local text = keel.statics("KismetSystemLibrary"):GetGameName()
```

### Objects go away

The game destroys things all the time, and everything when the map changes. Using an object that is gone is an error in your
script, not a crash of the game. If you keep one for longer than a moment, ask first:

```lua
local lamp = keel.find_first("PointLight")
keel.every(1, function()
    if not keel.valid(lamp) then return end
    keel.log(keel.path(lamp))
end)
```

The same object is always the same value: compare with `==`, and use objects as keys of a table.

## Hooks

A hook calls you when the game calls one of its functions.

```lua
keel.hook("VoyageDestructibleObjectComponent.TakeDamage", function(call)
    call.Damage = call.Damage * 2 -- before the game's function runs: change what it gets
end, function(call)
    keel.log("damage", call.Damage, "result", call.result) -- after it has run
end)
```

The name is `Class.Function`, with the class that defines the function. A full path works, too. The class need not be loaded yet:
the hook waits for it.

You can give one function (before) or two (before and after). `keel.hook_after(name, f)` is for after only. Both get `call`:

| | |
|---|---|
| `call.self` | the object the function was called on |
| `call.Damage` | a parameter, by its name in the engine; read it or set it |
| `call[1]`, `#call` | parameters by number, and how many there are |
| `call.result` | what the function returns. Set it in the *after* function. |
| `call:skip()` | the game's function does not run. Only in the *before* function; *after* runs all the same. |

```lua
-- nothing breaks any more
keel.hook("VoyageDestructibleObjectComponent.TakeDamage",
    function(call) call:skip() end,
    function(call) call.result = 0 end)
```

`call` is only good while the hook runs. If you need something later, keep the value: `local damage = call.Damage`.

Two things to know:

- If the game calls a function directly from its own C++ code, no hook can see it. Then nothing happens and there is no message.
  `keelctl hooks` counts the calls that were seen.
- Hooks on functions that run hundreds of times in a frame cost time. `keelctl perf` shows how much yours take.

## Keys, settings and commands

What the player can choose goes into [`settings.ini`](settings.md). Keel makes the page in the menu from it.

```lua
local speed = keel.config("speed.travel", 600) -- the second value counts if there is none
```

With a number as the second value you get a number, with `true` or `false` a boolean, with a string always a string. Without
a second value, Keel looks at the text itself: `600` becomes a number and `true` a boolean.

The player can change settings while the game runs. Ask when you need the value, or be told:

```lua
local waiting
local function listen()
    if waiting then keel.remove(waiting) end
    waiting = keel.on_key(keel.config("keys.use", "F8"), function() keel.notify("pressed") end)
end
listen()
keel.on_config(listen)
```

`on_key` knows Unreal's names of keys, also the mouse buttons and the wheel, `MouseScrollUp` and `MouseScrollDown`.
`keel.on_key("F8", f, "ctrl+shift")` wants those held as well. It does not know controllers.

A command of your own is the quickest way to try something. It is called with `keelctl fill 50` from a console window, if
developer mode is on ([how](debugging.md#developer-mode)):

```lua
keel.command("fill", "fill <percent>", function(args)
    return "filling to " .. (tonumber(args) or 100)
end)
```

## Time

```lua
keel.after(2.5, function() keel.log("two and a half seconds later") end)
keel.next_frame(function() keel.log("in the next frame") end)

local count = 0
local timer
timer = keel.every(1, function() -- every second
    count = count + 1
    if count == 10 then keel.remove(timer) end
end)

keel.on_tick(function(seconds) -- in every frame
    -- seconds: how long the last frame took. Multiply speeds with it.
end)
```

Everything that calls you back, except `on_unload`, returns a number, and `keel.remove(number)` ends it. Callbacks end by
themselves when the mod is switched off or loaded again.

Timers and `on_tick` **also run while the game is paused**, for example in the pause menu. If yours should not, ask first:

```lua
keel.every(1, function()
    local world = keel.world()
    if not world or keel.statics("GameplayStatics"):IsGamePaused(world) then return end
    keel.log("a second of the game")
end)
```

Do little in `on_tick`. `every(0.2, f)` is enough for most things.

## Making things

```lua
keel.on_key("F9", function()
    local at = keel.player():K2_GetActorLocation()
    local lamp = keel.own(keel.spawn("PointLight", { location = at, rotation = { Yaw = 90 }, scale = 1 }))
    lamp.PointLightComponent:SetMobility("Movable")
    lamp.PointLightComponent:SetIntensity(5000)
end)
```

`keel.spawn` takes the name of a class that is loaded, a class object, or the full path of a Blueprint class, which it loads:
`/Game/Dir/BP_Lamp.BP_Lamp_C`. `location`, `rotation` and `scale` can each be left out.

`keel.own` says that the thing belongs to your mod: it disappears when the mod is switched off or loaded again. Use it for
everything you make, or every change of your script leaves another lamp behind. For other changes, undo them in
`keel.on_unload`:

```lua
local movement, usual
keel.on_ready(function()
    movement = keel.player().CharacterMovement
    usual = movement.MaxWalkSpeed
    movement.MaxWalkSpeed = 1200
end)
keel.on_unload(function()
    if keel.valid(movement) then movement.MaxWalkSpeed = usual end
end)
```

`keel.load("/Game/Dir/Thing.Thing")` loads an asset, such as a mesh or a sound, and keeps it in memory for your mod. The game
stands still meanwhile, so do it in `on_ready`.

## Keeping values

| For how long | How |
|---|---|
| until the mod is loaded again | a variable |
| until the game ends, also across a reload of the script | `keel.remember("name", value)` and `keel.recall("name")` |
| for good | `keel.set_config("name", value)` and `keel.config("name")` |

`remember` keeps strings, numbers and booleans. `set_config` writes into the player's settings file, so use it for a few small
values, not in every frame. Keel gives scripts no other way to write a file.

Nothing of this goes into the game's own save files. But what your script changes *in the world* may, so read
[Saves](saves.md) before you publish. `keel.before_save` and `keel.after_save` help to keep things out of a save:

```lua
local fast, usual = 1200, 600 -- walking speed
local function walk(speed)
    local player = keel.player()
    if player then player.CharacterMovement.MaxWalkSpeed = speed end
end
keel.on_ready(function() walk(fast) end)
keel.before_save(function() walk(usual) end) -- the save gets the usual value
keel.after_save(function() walk(fast) end)
keel.on_unload(function() walk(usual) end)
```

## More than one file

`require "parts.menu"` runs `parts\menu.lua` of your mod once and gives you what it returns:

```lua
-- parts\menu.lua
local menu = {}
function menu.open() keel.notify("open") end
return menu
```

`keel.read_text("texts/list.txt")` gives you a text file of your mod as a string, or `nil` and the reason.

## When something is wrong

Errors are in `keel\keel.log`, with the file and the line:

```
ERROR [MyMod] on_key F8: main.lua:7: there is no property or function 'Helth' on BP_Player_C_0 (BP_Player_C). Did you mean 'Health'?
```

The game goes on, and so does the rest of your script: only the function with the mistake ends there. These also happen:

- A script with a mistake in the file itself, or that fails while it is loaded, is not started. The log and the Mods menu say why.
- After ten errors in 30 seconds the mod is stopped. Save a file, and it starts again.
- A function that runs for more than a second is ended and not called again until the script is loaded again. While `main.lua`
  is loaded it is 5 seconds.

To carry on after an error, use Lua's `pcall`. `keel.log` takes any number of values and prints objects as their path. A table
shows only as `table: 0x...`; print its members.

If the game itself crashes in a function you called, Keel stops your mod and tries to keep the game going. Restart the game
then.

## Reference

`f` is a function. *Returns a number* means: for `keel.remove`.

### When something happens

| | Calls you |
|---|---|
| `keel.on_ready(f)` | once in every world, as soon as the player is there; also after a reload. Returns a number. |
| `keel.on_world(f)` | with the new world, or `nil`, when it changes. Returns a number. |
| `keel.on_tick(f)` | in every frame with its length in seconds. Returns a number. |
| `keel.after(seconds, f)` | once, later. Returns a number. |
| `keel.every(seconds, f)` | again and again. Returns a number. |
| `keel.next_frame(f)` | once, in the next frame. Returns a number. |
| `keel.on_key(key, f [, with])` | when a key is pressed. `key`: Unreal's name, or a Windows key code. `with`: `"ctrl"`, `"shift"`, `"alt"`, joined with `+`; exactly these must be held. Returns a number, or nothing if `key` is `""` or `"None"`. |
| `keel.on_config(f)` | when a setting was changed. Returns a number. |
| `keel.before_save(f)`, `keel.after_save(f)` | when the game begins to save, and when it is done. Returns a number. |
| `keel.on_unload(f)` | before the mod is switched off or loaded again, the last one first. Not when the game closes. |
| `keel.hook(name, before [, after])` | when the game calls a function, see [Hooks](#hooks). `before` can be `nil`. Returns a number. |
| `keel.hook_after(name, f)` | the same as `keel.hook(name, nil, f)` |
| `keel.command(name, help, f)` | with the rest of the line as a string, for `keelctl name ...`. What `f` returns is the answer. Returns a number. |
| `keel.remove(number)` | ends any of these that returned a number |

### Finding and making

| | |
|---|---|
| `keel.find(path)` | the object with this full path, or `nil` |
| `keel.find_first(class)` | the first object of a class or of one made from it, or `nil` |
| `keel.find_all(class)` | a list of all of them |
| `keel.player()` | the player's character, or `nil` |
| `keel.controller()` | the player's controller, or `nil` |
| `keel.world()` | the world, or `nil` |
| `keel.statics(class)` | the object to call the functions of a library on, or `nil` if the class is not loaded |
| `keel.class_of(name)`, `keel.class_of(object)` | the class itself, for functions that want one |
| `keel.load(path)` | loads an asset and keeps it loaded; `nil` if there is none |
| `keel.spawn(class [, {location=, rotation=, scale=}])` | a new actor in the world |
| `keel.own(object)` | it goes away with your mod. Returns the object. |
| `keel.keep(object)` | the game does not unload it as long as your mod runs. Returns the object. |

Where a class is wanted, its short name is enough: `"PointLight"`, and with `_C` at the end for Blueprints: `"BP_Lamp_C"`.

### About objects

| | |
|---|---|
| `keel.valid(object)` | does it still exist? `false` for `nil`, too |
| `keel.name(object)` | `BP_Lamp_C_2` |
| `keel.path(object)`, `tostring(object)` | the full path |
| `keel.class_name(object)` | `BP_Lamp_C` |
| `keel.is_a(object, class)` | is it of this class, or of one made from it? |

### Settings, values, other

| | |
|---|---|
| `keel.config(key [, default])` | a setting, see [above](#keys-settings-and-commands) |
| `keel.set_config(key, value)` | changes it for good, as the player would |
| `keel.remember(key, value)`, `keel.recall(key)` | until the game ends; `nil` forgets it |
| `keel.read_text(file)` | a text file of your mod, or `nil` and the reason |
| `keel.log(...)`, `print(...)` | writes a line into `keel.log` |
| `keel.warn(...)` | the same, as a warning |
| `keel.notify(text [, seconds])` | a short message on the screen, 4 seconds if you do not say |
| `keel.mod_running(id)` | is another mod running? Its id is the name of its folder. |
| `keel.version` | of Keel: `"0.9.0"`. Say in `mod.ini` which one you need. |

### What there is of Lua

All of `string` (without `dump`), `table`, `math`, `utf8`, `coroutine` and the base functions. `os` has only `time`, `date`,
`clock` and `difftime`, `debug` only `traceback`. `load` takes text only. `collectgarbage("count")` works; its other options do
nothing. There is no `io`, `package`, `dofile` or `loadfile`, and no `__gc` in metatables.

## Coming from UE4SS

`require "keel.ue4ss"` gives you some familiar names, as globals and as the table it returns. It is a help for moving simple
scripts, not a way to run UE4SS mods: anything that is not in this table does not exist here.

```lua
require "keel.ue4ss"

RegisterKeyBind(Key.F8, { ModifierKey.CONTROL }, function()
    local lamp = FindFirstOf("PointLight")
    if lamp then print(keel.path(lamp)) end
end)
```

| UE4SS | With `keel.ue4ss` | In Keel |
|---|---|---|
| `Scripts/main.lua`, `enabled.txt` | | `main.lua` in the mod's folder, and a `mod.ini` |
| `RegisterHook(path, f)` | the same. `/Script/...` paths call `f` before the game's function and an optional second function after it, other paths call `f` after it | `keel.hook("Class.Function", before, after)` |
| `self:get()`, `param:get()`, `param:set(v)` in a hook | the same | `call.self`, `call.Name`, `call.Name = v` |
| `UnregisterHook(path, pre, post)` | the same | `keel.remove(number)` |
| `RegisterKeyBind(key, modifiers, f)` | the same, for the usual keys of `Key` | `keel.on_key("F8", f, "ctrl")` |
| `FindFirstOf("Class")` | returns `nil` if there is none | `keel.find_first("Class")` |
| `FindAllOf("Class")` | returns `nil` if there is none | `keel.find_all("Class")`, an empty list if there is none |
| `StaticFindObject(path)` | returns `nil` if there is none | `keel.find(path)` |
| `ExecuteInGameThread(f)` | runs `f` in the next frame | not needed: everything runs there. `keel.next_frame(f)` |
| `ExecuteWithDelay(ms, f)` | the same | `keel.after(seconds, f)` |
| `LoopAsync(ms, f)` | in the game's thread; `return true` ends it | `keel.every(seconds, f)` |
| `print(...)` | writes a line | `keel.log(...)` |
| `object:IsValid()` | | `keel.valid(object)` |
| `object:GetFullName()`, `object:GetFName():ToString()` | | `keel.path(object)` has no class name in front; `keel.name(object)` |
| `object:GetClass()`, `object:IsA(class)` | | `keel.class_of(object)`, `keel.is_a(object, "Class")` |
| `text:ToString()` | | not needed: texts and names are strings |
| `array:ForEach(f)`, `#array`, `array[1]` | | lists are ordinary tables, and copies: write them back |
| `NotifyOnNewObject(class, f)` | | hook a function the object calls at its start, or look with `keel.every` |
| `RegisterConsoleCommandHandler` | | `keel.command` |
| `io`, `os.execute`, C modules | | not available; make a [C++ mod](native-mods.md) |

UE4SS runs some callbacks in threads of their own. In Keel everything runs in the game's thread, so a long loop holds up the
game.

## Limits, and what they protect

Keel and its Lua give a mod no function to

- read or write files outside its own folder; it can read there, and write only its settings;
- start programs, load DLLs, use the network or see the clipboard;
- load Lua bytecode, which could be used to break out of Lua;
- see or change the variables of another Lua mod.

It also cannot

- hold up the game for ever: it is ended after a second (5 while it is loaded), not counting most of the time the game needs for
  the functions it calls;
- use more than 256 MB of memory, or 16 MB for a single text; or have more than 2000 callbacks at once.

That is much less than what a DLL can do, but it does **not make an unknown script safe**:

- A script can call **any function that the engine and the game know by name**, and change any value in them. That is what mods
  are for. Some of these functions write files, also outside the mod's folder, open web pages, or change and delete saves.
  Others close the game or crash it. Keel does not hold any of them back.
- The limits are ordinary code and may have mistakes. If you find a way around one, please report it as
  [SECURITY.md](../../SECURITY.md) describes.

So read a script before you run it, or trust the person who wrote it. The good thing about Lua mods is that you can: they are text.
