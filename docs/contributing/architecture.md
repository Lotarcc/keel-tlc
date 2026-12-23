# How Keel works inside

This page is for people who want to change Keel, or who want to know what it does to their game before they trust it.

## The parts

| Folder | What it becomes | What it does |
|---|---|---|
| `src/proxy` | `dsound.dll` | is loaded by the game, starts Keel, and passes everything else on to Windows |
| `src/core` | `keel.dll` | the loader: finds the engine, loads mods, runs hooks, content and the Mods tab |
| `src/common` | in all of them | plain file work: `mod.ini`, `settings.ini`, load order, save copies |
| `src/manager`, `src/ctl` | `keelctl.exe` | installs, checks and packs mods without the game, and talks to a running one |
| `src/gui` | `KeelManager.exe` | a window over `keelctl --json` |
| `include/keel` | the SDK | `keel_api.h` is the binary interface, `keel.hpp` the comfortable C++ on top of it |
| `third_party` | in `keel.dll` | MinHook and Lua, unchanged |

Only `src/core` knows the game. `src/common` and `src/manager` know files, and are tested without the game.

## From starting the game to the first mod

1. Windows loads `dsound.dll` from the folder of the game, because the game uses the system library of that name. Ours passes every call on to the one of Windows. If the program is the game and `-nokeel` is not in its command line, it starts a thread that loads `keel\keel.dll`.
2. That thread opens the log, looks at how the last session ended, links the pak folders of mods, and copies the saves if they changed. All of this happens before a save can be loaded.
3. It waits until the engine is up, and searches it: the table of names, the list of all objects, and the table of script instructions. They are recognised by their structure, not by fixed addresses, so an ordinary game update does not matter.
4. It checks that the engine is laid out as Keel expects: known functions must have the known parameters in the known places, and a few virtual functions must contain the code they should. **If anything does not fit, Keel stops here. Nothing in the game has been changed up to this point.** Only the pak folders are linked already, and the message to the player says so. The copy of the saves from before is set apart.
5. It replaces one pointer, the engine's tick function. From then on Keel works inside the game's own frame.
6. In the first frame it proves itself again by calling harmless engine functions and converting values. If that fails, it stops.
7. Mods are sorted by their needs, conflicts and priority (`manifest::resolve`), and loaded.

## The game thread

Everything happens on the game thread, once per frame: callbacks, timers, commands from `keelctl`, content, and the Mods tab. Only `log` and `post` may be called from another thread. That is why mods need no locks.

## Hooks

Unreal calls its functions in several ways, so Keel changes the function rather than the caller:

- **Script functions (Blueprint):** the first instruction is replaced by one that the engine does not use, and Keel handles it. Every way into the function is seen, and the parameters are already there.
- **Native functions:** the pointer to the native code in the function's own record is replaced by a small stub.
- **Raw detours:** for code that Unreal knows nothing about, through MinHook. This is a last resort, because it depends on the exact build.

Hooks wait until their class is loaded, and are set again when it is unloaded and comes back.

## When a mod fails

- **Mistakes** in a mod (an exception, a wrong name) are logged and end that callback. Many in a short time stop the mod.
- **Crashes** in a mod are caught at the border between Keel and the mod. The mod is stopped, its callbacks and hooks are taken out, and the things it owns are removed. If the crash was inside the engine's code, Keel cannot repair what the engine was doing, and the log advises a restart.
- **If the game dies**, a small file that Windows keeps up to date (`state\ledger.bin`) still says which mod was running. At the next start that mod is off.
- **Lua mods** get a Lua without access to files outside their folder, native code and other programs, and a script that never ends is stopped. But they may call every function of the engine that Unreal knows by name, as a C++ mod can, and some of those write files, open web pages or change saves. Keel has no list of forbidden functions.

A DLL has no limits. It shares the process with the game and can do whatever the player can. Keel catches accidents, not intentions.

## The promise to mods

`keel_api.h` is plain C. The table of functions only grows at its end, and nothing in it changes meaning while `KEEL_API_VERSION` stays the same. So a mod built today runs in a later Keel without being built again. `keel.hpp` is compiled into each mod and may change freely.

## The outside world

- **Files:** everything is in the `keel` folder, except the links to paks.
- **`state\status.ini`** is written by the loader and read by the tools. This is how the manager knows what runs.
- **The pipe** `\\.\pipe\keel-<process id>` takes commands from `keelctl`. It can only be opened by the same Windows user on the same PC.
- **Network:** none in the loader and in `keelctl`. Keel Manager looks for updates only if the player allows it.

## Where the knowledge about the engine comes from

- The structures in `src/core/engine.h` were worked out by compiling the engine's own headers with the settings of a finished game, and reading the sizes and offsets. The headers themselves are not in this repository and must never be. `static_assert`s in the file keep the numbers together.
- Positions of virtual functions come from the same source and are checked in the running game before they are used.
- Names of classes and functions of the game were read in the running game, with commands such as `keelctl class` and `keelctl find`.

If you add something here, say in your pull request where it comes from, and add a check that stops Keel when it no longer fits. See [Contributing](../../CONTRIBUTING.md#what-must-never-be-in-this-repository).
