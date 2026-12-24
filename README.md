# Keel

**Mods for The Last Caretaker, in one place: install them, switch them on and off, and keep your saves safe.**

![The Mods tab in the main menu of the game](docs/images/mods-tab.jpg)

Keel is a mod loader. You put it into the game folder once, and from then on every mod is simply a folder of its own.
It adds a **MODS** entry to the main menu, copies your saves before anything can go wrong, and never changes a file of the game.

- Switch each mod on or off in the main menu. Many changes work at once; if one needs a restart, Keel says so.
- Change the settings of your mods in the same menu. They are kept when a mod is updated.
- If a mod crashes, Keel stops that mod and tries to keep the game running. If the game dies anyway, that mod stays off at the next start.
- If a game update changes too much, Keel says so and leaves the game alone.

This is version 0.9, a public beta. It is tested with the Steam version, game build 0.12.0.656598 (Update 8).
The Epic version, the demo, and Linux or Steam Deck have not been tested.

## Install

1. Download `Keel-<version>.zip` from the [Releases page](https://github.com/Lotarcc/keel-tlc/releases) and close the game.
2. In Steam, right-click The Last Caretaker, then **Manage**, then **Browse local files**. You see a folder called `Voyage`.
3. Unpack the zip there, so that its `Voyage` folder joins the one you see. Start the game: the main menu now has **MODS**.

Mods are installed the same way: unpack them in the same place. A good first one is the [dock crane](https://github.com/Lotarcc/keel-dock-crane), which lets you work the big cranes at the Depot A dock.

![The dock crane, made with Keel](docs/images/crane.jpg)

More help: [installing step by step](docs/players/install.md), [using mods](docs/players/using-mods.md).

### Would you rather have a window for it?

Keel Manager is a separate, optional download for Windows. It installs mods, switches them, shows their settings and brings back older saves, all without starting the game.

![Keel Manager](docs/images/manager.png)

## Questions

**Is it safe?**
Keel does not change game files, never goes online and is open source. Mods are another matter: a mod with a `.dll` is an ordinary program with full access to your PC, and Keel cannot limit what it does. A script can do less, but it is not harmless either. Install only mods from people you trust. [More about safety](docs/players/safety.md).

**My antivirus complains.**
Keel starts together with the game and changes how it behaves while it runs. Some antivirus programs distrust anything that does that. Do not switch your antivirus off: [check that your download is the real one first](docs/players/safety.md#check-your-download).

**Windows says that Smart App Control blocked it.**
Keel is not signed with a paid certificate yet, and Smart App Control has no exceptions for single programs. [What you can do](docs/players/safety.md#smart-app-control).

**What happens when the game is updated?**
Steam leaves Keel and your mods where they are. At each start Keel checks that it still understands the game. If it does not, it tells you and leaves the game alone, and you wait for a new Keel. Only mods with `.pak` files are still loaded then. [What to do meanwhile](docs/players/troubleshooting.md#after-a-game-update).

**What about my saves?**
Keel copies them at the start of the game whenever they have changed, and keeps the last 5 copies. A save made while a mod is off can lose what that mod added. [How saves and mods work together](docs/players/saves.md).

**Can I use it next to UE4SS, DML, AssetBridge or Vortex?**
Yes for the first three: we have run all of them together with Keel in one game. Vortex has not been tested yet. [What each one is for](docs/players/other-mod-tools.md).

**Something broke. Can I ask the developers of the game?**
Please do not. They do not support a modded game. Remove your mods first, and if the problem is still there, it is theirs. If it is gone, [look here](docs/players/troubleshooting.md) or [tell us](https://github.com/Lotarcc/keel-tlc/issues/new/choose).

**How do I get rid of it?**
Close the game and delete `dsound.dll` and the `keel` folder from `Voyage\Binaries\Win64`. The `keel` folder also holds the copies of your saves. If you want to keep them, move `keel\state\saves` somewhere else first. [All steps](docs/players/install.md#remove-keel), also for mods with content packs.

To play just once without mods, add `-nokeel` to the launch options in Steam. Do not save in a game you play with mods then: what the mods added would be lost. [More about that](docs/players/saves.md).

## Make a mod

You do not need to be a programmer to start.

| What you want | How | Needs |
|---|---|---|
| New items and skills, other numbers, new pictures | [Text files](docs/authors/content-mods.md) | A text editor |
| New behaviour: react to what happens, keys, timers | [Lua scripts](docs/authors/lua.md) | A text editor |
| Anything the engine can do, at full speed | [C++](docs/authors/native-mods.md) | Visual Studio Build Tools |

This is a whole mod. Save it as `keel\mods\Hello\main.lua`; change it while the game runs, and Keel loads it again:

```lua
keel.on_key("F8", function()
    keel.notify("Hello from my first mod")
end)
```

Start with [Your first mod](docs/authors/getting-started.md). When it is ready, [pack and publish it](docs/authors/packaging-and-publishing.md).

## Other tools for this game

People made mods for this game long before Keel, and Keel replaces none of their tools.

| Tool | What it does | Take it when |
|---|---|---|
| [UE4SS](https://github.com/UE4SS-RE/RE-UE4SS) | Lua and C++ mods for a great many Unreal games, with a live viewer and tools that dump the game's classes | the mod you want asks for UE4SS, or you want to explore the game |
| [DML](https://www.nexusmods.com/thelastcaretaker/mods/77) | Loads Blueprint mods from pak files and unlocks the console, without any DLL | the mod you want is a Blueprint mod ("LogicMod") |
| [AssetBridge](https://www.nexusmods.com/thelastcaretaker/mods/225) | Lets several add-on mods that bring their own asset lists work together | you install several such add-ons and their items or recipes go missing |
| [Vortex](https://github.com/Nexus-Mods/Vortex) with [ChemBoy1's extension](https://www.nexusmods.com/site/mods/1624) | A mod manager for many games; the extension puts each kind of mod for this game in the right place | you mostly use mods from Nexus Mods and want one manager for all of them |
| Keel | Loads content, Lua and C++ mods made for Keel; switches in the main menu, settings, save copies | the mod you want is made for Keel, or you want to make one for this game |

Mods made for UE4SS or DML do not run in Keel. There is a [longer comparison](docs/players/other-mod-tools.md).

## How it is made

Most of the code was written with AI tools. The project is directed, reviewed and tested in the game by its maintainer; the source, the tests and the build are open so that you can judge the result yourself.

- [How Keel works inside](docs/contributing/architecture.md)
- [Build it, test it, change it](CONTRIBUTING.md)
- [All documentation](docs/README.md)
- [What changed](CHANGELOG.md)

## Licence

Keel is under the [MIT licence](LICENSE). The SDK headers, templates and examples are under [MIT-0](include/LICENSE), so you can use them in your own mod without naming anybody.
It contains Lua and MinHook: see [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).

Keel is unofficial. It is not affiliated with or endorsed by Channel37 Ltd or Epic Games. "The Last Caretaker" is a trademark of Channel37 Ltd. Unreal is a trademark of Epic Games.
