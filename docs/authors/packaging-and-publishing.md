# Pack and publish

## The archive

An archive is laid out from the game's folder. Then everything works: Keel Manager, Nexus Mods' own managers, and unpacking by
hand.

```
Voyage\Binaries\Win64\keel\mods\MyMod\mod.ini
Voyage\Binaries\Win64\keel\mods\MyMod\MyMod.dll
Voyage\Binaries\Win64\keel\mods\MyMod\settings.ini
```

You do not have to build it by hand:

- C++: `cmake --build build --config Release --target MyMod-zip`
- everything else: `keelctl pack <the mod's folder>`

Both take the version from `mod.ini` and name the file `MyMod-1.2.3.zip`. `keelctl pack` also looks for mistakes and leaves
out source files.

**Do not put in:** `Keel` itself, `keel\config`, other people's mods, files of the game, `.pdb` files, or `.exe` and `.bat`
files. Mod sites hold back archives with programs in them.

## Before you publish

1. `keelctl check <folder>` finds nothing.
2. Install the archive itself, not your work folder, best on a PC where the mod has never been.
3. Switch it off and on while you play, with Keel Manager or `keelctl disable MyMod` and `keelctl enable MyMod`. Is everything
   back as it was?
4. Save with it, load without it. See [Saves](saves.md).
5. Try it with a second mod.
6. Build in **Release**. The CMake function of the SDK puts the C++ library into the DLL, so players need nothing extra.
7. For C++: publish the source, or say why not. A DLL is a program, and careful people ask.

## Version numbers

Three numbers, `1.2.3`, as [semver.org](https://semver.org) has it:

- the **last** one for corrections: `1.2.4`
- the **middle** one for something new: `1.3.0`
- the **first** one when something breaks: settings start over, saves do not fit, mods that need yours must change: `2.0.0`

Below `1.0.0` you promise nothing yet. A preview is `1.3.0-beta.1` and counts as older than `1.3.0`. Never publish two different
files with the same number.

Change it in one place, `mod.ini`. The archive, the manager and other mods take it from there.

## GitHub

The C++ template comes with a workflow. Every push is built. A tag also makes a release with the archive in it:

```
git tag v1.2.0
git push origin v1.2.0
```

The tag must be the version in `mod.ini` with a `v` in front.

With `update = github:you/MyMod` in `mod.ini`, Keel Manager offers players the new version, if they allowed it to look. For
that, a release needs:

- a tag such as `v1.2.0`, or `MyMod-1.2.0` if one repository has several mods;
- exactly one `.zip` for players, or one whose name begins with the mod's name;
- not to be a draft or, for normal players, a pre-release.

## Nexus Mods

The game's page is [nexusmods.com/thelastcaretaker](https://www.nexusmods.com/thelastcaretaker).

- Add [Keel](https://github.com/Lotarcc/keel-tlc) to the **requirements**, and say "needs Keel" in the first lines.
- Give the file the version from `mod.ini`.
- Write what it does, what it does to saves, and the game build you tested.
- Then put `update = nexus:<number of your page>` into `mod.ini` if you do not use GitHub. The manager shows it as a link.

## What to write on the page

- What the player gets, in one sentence, and a picture.
- Needed: Keel, and which version of the game you tested.
- Settings and keys.
- What happens to saves when the mod is removed.
- Where to report problems. **To you, not to the developer of the game:** they give no support for modded games.
- That it is a fan-made mod. Do not use the developer's logo, or a name that sounds official.

## After a game update

Most mods survive one, because they use names and not addresses. Try yours, change `game` in `mod.ini`, and publish a new last
number if something had to change. If a class or function is gone, `keel.log` names it.
