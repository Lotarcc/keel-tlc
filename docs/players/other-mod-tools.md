# Keel and other mod tools

People made mods for The Last Caretaker long before Keel, with tools that work well. Keel does not replace them. This page helps you choose.
The facts come from the public pages of each tool, read in December 2026. If something is wrong or out of date, please [tell us](https://github.com/Lotarcc/keel-tlc/issues/new/choose).

**The simple rule: use the tool that the mod you want asks for.** Mods made for one mostly do not run in another; Blueprint mods are the exception, see [DML](#dml).

## UE4SS

[RE-UE4SS](https://github.com/UE4SS-RE/RE-UE4SS) is a modding platform for Unreal games from 4.7 to 5.8. It runs Lua and C++ mods, loads Blueprint mods, and has tools Keel does not have: a live viewer for every object in the game, and dumpers for headers and mappings. It has a large community and [good documentation](https://docs.ue4ss.com). Many mods for this game need it.

Take UE4SS when the mod you want asks for it, when you make mods for several games, or when you want to explore how a game is built.

Take Keel when you want something made for this one game: a switch for every mod in the main menu, settings that survive updates, copies of your saves, new items from a text file, and mods that are stopped when they crash.

Keel has a small helper for authors with [familiar names from UE4SS](../authors/lua.md#coming-from-ue4ss), for moving simple scripts. It does not run UE4SS mods.

## DML

[DML (DmgModLoader)](https://www.nexusmods.com/thelastcaretaker/mods/77) by dmgvol loads Blueprint mods, also called LogicMods. It is itself a pak mod, so it needs no DLL at all. It also unlocks the console and adds commands such as a free camera. It does not run Lua.

Take DML when you want no DLL in your game folder, or its console commands.

Blueprint mods made for DML or for UE4SS also run in Keel, because the way they are built is the same: `Name.pak` with `/Game/Mods/Name/ModActor` in it. Give the archive to Keel Manager or to `keelctl install`. The mod then gets its own folder in `keel\mods` and a switch in the MODS menu. A mod that uses DML's own commands still needs DML.

You can also keep DML and Keel together: they use different files and folders. Keep each mod in only one place, `Content\Paks\LogicMods` or Keel. If both have it, Keel notices that it is already running and does not start it a second time. Tested with DML 0.6 and its DevMenu mod: installed for DML, installed in Keel, and in both places at once.

## AssetBridge

[AssetBridge](https://www.nexusmods.com/thelastcaretaker/mods/225) by NotLazy solves one problem: several add-on mods that each bring their own list of assets get in each other's way, and recipes or build tasks go missing. AssetBridge joins these lists when the game starts. It does nothing for you if you do not use such add-ons.

Items from a Keel content file do not go through that list, so mods with only text files do not need AssetBridge. Other add-ons may.

## TLCFramework

[TLCFramework](https://github.com/scottricity/TLCFramework) is a framework for UE4SS. It adds a Mods page to the pause menu and has tools for own items, paints and player models. Keel's page is in the main menu, so you can have both. F10 opens its menu, but UE4SS also uses that key for the console; that has nothing to do with Keel.

## Vortex

[Vortex](https://github.com/Nexus-Mods/Vortex) is the mod manager of Nexus Mods, and [ChemBoy1's extension](https://www.nexusmods.com/site/mods/1624) teaches it this game. It downloads, installs, sorts and removes mods, and knows where UE4SS, Blueprint and pak mods belong.

Vortex manages files; Keel runs mods. So you can use both. We have not tested it yet. This is what we expect from the rules on the extension's page:

- Keel and most Keel mods have a `Voyage` folder at the top, which the extension puts into the game folder as it is. That is what they need.
- An archive with a `.pak` in it is treated as a pak mod, and only the pak files are installed. Install Keel mods with a `paks` folder by hand or with Keel Manager.

Keel Manager handles only mods made for Keel. If most of your mods come from Nexus Mods, Vortex is the better home for them.

## Together

Each loader starts through a different file: UE4SS uses `dwmapi.dll`, AssetBridge `version.dll`, Keel `dsound.dll`, and DML none. They do not get in each other's way. In December 2026 we ran each of these next to Keel 0.9.0, and then all of them in one game (Steam, build 0.12.0.656598), with the dock crane at work and Keel's own items loaded:

| Tool | Version |
|---|---|
| UE4SS | 4.0.0, and the experimental build 4.0.0-78 |
| DML | 0.6, with DevMenu 0.6 |
| AssetBridge | 0.4.1 |
| TLCFramework | 1.0.0 |

These were short tests, not a whole playthrough. Keep copies of your saves, and [tell us](https://github.com/Lotarcc/keel-tlc/issues/new/choose) if you find something.

With UE4SS the game opens a small window at the start, "Mods detected". That is the game's own question. Press **OK**, or nothing goes on.

Two mods that change the same thing can still disagree, whichever tools load them.
