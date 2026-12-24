# Changelog

What changed for players and mod authors. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow [Semantic Versioning](https://semver.org).

## [Unreleased]

## [0.9.2] - 2026-12-24

### For mod authors

- `leave_behind` and `leave_everything`: what a mod made can stay in the world when it is reloaded or switched off, so that what the player built on it does not fall. [How](docs/authors/saves.md#when-your-mod-is-reloaded-or-switched-off)
- `keel/ground.hpp`: players who save on a floor that only your mod has are back on it after loading. [How](docs/authors/saves.md#floors-that-only-your-mod-has)

## [0.9.1] - 2026-12-24

### For players

- Tested next to UE4SS, DML, AssetBridge and TLCFramework, also all of them together. [Details](docs/players/other-mod-tools.md#together)
- `keelctl` says what to do when the game waits for an answer in its own window about mods.
- A script that was stopped and then repaired is no longer listed as stopped.

### For mod authors

- Texts of the game are read as the player sees them, in the player's language. Before, names of items came as `LOCTABLE("...")`.

## [0.9.0] - 2026-12-24

The first public version, a beta. Tested with the Steam version of the game, build 0.12.0.656598 (Update 8).

### For players

- **MODS** in the main menu: every mod with a switch, and its settings.
- Mods live in their own folders. No file of the game is changed.
- Your settings for a mod are kept apart from the mod and survive its updates.
- Copies of your saves, made when the game starts and they have changed. The last copy from before a mod went away is kept apart.
- A mod that crashes is stopped. If the game died because of it, it stays off at the next start.
- Keel checks the game at every start and leaves it alone if it does not recognise it.
- Blueprint mods made for DML or UE4SS can be installed like Keel's own, with a switch.
- Keel Manager, a separate download: install and remove mods, settings, profiles, saves, updates, and a report for bug reports. It goes online only if you allow it.
- `keelctl`, the same for the command line.

### For mod authors

- Content mods: new items and skills, textures, and changes to the game's data, written in text files.
- Lua mods: loaded again whenever you save the file. Lua 5.4, without access to files and programs of its own.
- C++ mods: call and hook engine and Blueprint functions, read and write properties, use your own models and pictures.
- Requirements, conflicts and load order between mods.
- `keelctl new`, `check` and `pack` to start, test and ship a mod.

### Known limits

- Not tested: Epic, the demo, Linux, Steam Deck, and use next to UE4SS, DML, AssetBridge or Vortex.
- The files are not signed, so Smart App Control in Windows 11 can block them.
- When Keel does not recognise the game, mods with `.pak` files are still loaded.

[0.9.2]: https://github.com/Lotarcc/keel-tlc/releases/tag/v0.9.2
[0.9.1]: https://github.com/Lotarcc/keel-tlc/releases/tag/v0.9.1
[0.9.0]: https://github.com/Lotarcc/keel-tlc/releases/tag/v0.9.0
