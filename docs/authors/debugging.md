# Finding mistakes

## The log

Everything starts with `keel\keel.log` in `Voyage\Binaries\Win64`. Each line names the mod it comes from. The time before is in
`keel.log.prev`.

Watch it live in PowerShell:

```powershell
Get-Content keel.log -Wait -Tail 20
```

Write into it with `keel::log("...")` and `keel::warn("...")`, or `keel.log` in Lua. `keel::notify("...")` shows a line in the
game.

## What the messages mean

| Message | What to do |
|---|---|
| `no property 'X' on ...` | The name is wrong, or the thing is of another class. `keelctl class <Class>` shows what there is. |
| `'X' is a FloatProperty of 4 bytes, which does not match the C++ type used` | Use the type that is named: `get<float>`. |
| `property 'X' used on a destroyed or empty object` | Check `if (object)` before you use it. |
| `no function 'X' on ...` | As above. Only functions known to the engine by name can be called. |
| `X takes fewer arguments` | Look at the order with `keelctl class`, or use `keel::Invoke` with names. |
| `... was called from another thread` | Wrap it in `keel::post`. |
| `suspended after 10 errors in 30 s` | A mistake in every frame. The first message is the one that matters. |
| `a DLL it needs is missing` | It needs another DLL that is not there. Build it with `keel_add_mod`, or put that DLL into the mod's folder. |
| `its DLL is not a Keel mod` | There is no `KEEL_MOD` in it. |
| `CRASHED in ...` | See [below](#a-crash). |

Lua mods have [messages of their own](lua.md#when-something-is-wrong).

A hook that never runs has no message. Look at `keelctl hooks`: is the class loaded, is the function counted? If the game calls
it directly from its own C++ code, a hook cannot see it; look for an event or a caller instead.

## The command line

`keelctl.exe` talks to the running game. It comes with Keel Manager.

| Command | What it does |
|---|---|
| `status`, `mods` | is everything running? |
| `log 100` | the last 100 lines |
| `find <Class> [max]` | loaded objects of a class, with their paths |
| `info <object>` | every property with its value |
| `get <object> <property>` | one of them |
| `class <Class> [all]` | properties and functions with their types; `all`: also those it inherits |
| `hooks`, `conflicts` | which functions are hooked, and by whom |
| `perf` | how much time each mod takes in a frame |
| `content` | what became of content files |

`<object>` is a full path, or a class name for the first one there is: `keelctl info VoyageCharacter`.

### Developer mode

These can change the running game, so they need `developer = true` under `[keel]` in `keel\keel.ini` and a restart:

| Command | What it does |
|---|---|
| `set <object> <property> <value>` | tries a value before you write code for it |
| `call <object> <Function> [name=value ...]` | tries a function |
| `reload <mod>` | loads it again, though nothing changed |
| `dump` | writes all classes into text files under `keel\dump`, to search in |
| commands of your mod | whatever you add with `keel::command` |

A command of your own is the quickest way to test one part without playing up to it:

```cpp
#include <keel/world.hpp>

KEEL_MOD {
    keel::command("up", "up <cm>: lifts the player", [](std::string how_far) {
        auto p = keel::player();
        if (!p) return std::string("no player yet");
        auto at = keel::location(p.pawn);
        at.z += atof(how_far.c_str());
        return std::string(keel::teleport(p.pawn, at) ? "done" : "there is no room");
    });
}
```

## Changing code while the game runs

Build with the `-install` target; the game takes the new DLL within a few seconds. Static variables start over, and
`on_ready` runs again. If something is left over from the version before, your `on_unload` forgot it.

With a debug build (`--config Debug`) and Visual Studio you can stop in your code: **Debug, Attach to Process**, choose the
game, and open the source file. Keel loads a copy of the DLL from `keel\state\shadow`. If Visual
Studio has no symbols for it, give it the `.pdb` from `build\symbols`. While the game stands still it cannot save, so do that with a test save.

## A crash

If your code crashes, the log has the place and the way there:

```
ERROR [MyMod] CRASHED in tick: access violation reading 0x18 at MyMod.3.dll+0x1a2c
    MyMod.3.dll+0x2f10
    ...
```

Your mod is off then, the game usually goes on. Visual Studio finds the line for an address: attach to the game, open
**Debug, Windows, Disassembly**, and type the address. Quicker is to look at what the callback named in the log does with
pointers. The SDK's own functions throw instead of crashing, so it is nearly always a pointer, an index, or a callback that uses
a local variable by reference which is gone by then:

```cpp
double height = 100;
// wrong: [&] keeps a reference to a variable that no longer exists when the timer fires
// keel::after(1, [&] { keel::log(std::to_string(height)); });
keel::after(1, [height] { keel::log(std::to_string(height)); }); // right: a copy
```

If the crash was inside the game's own code, your mod probably gave it something it did not expect. Restart the game before you
go on: it may be left half done.

If the game itself went down while your mod was running, the mod is off at the next start. Switch it on again in the **MODS**
menu.

## It works for me

`keelctl report` packs logs and the list of mods into one file. Ask people for it when they report a problem.
