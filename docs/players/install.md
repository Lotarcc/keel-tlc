# Install, update and remove Keel

## Install

You need The Last Caretaker on Steam, on Windows 10 or 11.

1. **Close the game.**
2. **Download** `Keel-<version>.zip` from the [Releases page](https://github.com/Lotarcc/keel-tlc/releases). You do not need the other files there.
3. **Open the game folder.** In Steam, right-click The Last Caretaker, choose **Manage**, then **Browse local files**. A folder opens that contains, among others, a folder called `Voyage`.
4. **Unpack the zip into that folder.** The zip contains a `Voyage` folder too, and Windows joins the two. Nothing of the game is replaced.
5. **Start the game.** The main menu now has **MODS**.

These files must now exist, seen from the folder that Steam opened:

```
Voyage\Binaries\Win64\dsound.dll
Voyage\Binaries\Win64\keel\keel.dll
```

If **MODS** is missing, see [When something goes wrong](troubleshooting.md#there-is-no-mods-in-the-main-menu).

## Add a mod

Close the game and unpack the mod's archive in the same place as Keel. Each mod ends up in a folder of its own:

```
Voyage\Binaries\Win64\keel\mods\DockCrane\
```

If an archive starts with the mod's own folder instead of `Voyage`, put that folder into `keel\mods`.
Or let [Keel Manager](using-mods.md#keel-manager) do it; it understands both kinds.

## Update

Close the game first.

- **Keel:** unpack the new version over the old one.
- **A mod:** delete its folder in `keel\mods`, then unpack the new version. Unpacking over the old one can leave files behind that the new version no longer has, and Keel would still read them.

Your settings are kept in a different folder, `keel\config`, so they stay. Keel Manager and `keelctl install` replace the whole folder of a mod by themselves.

After a game update you normally have nothing to do. If Keel no longer understands the game, it tells you, and you wait for a new version. [What to do meanwhile](troubleshooting.md#after-a-game-update).

## Play once without mods

In Steam, right-click the game, choose **Properties**, and write `-nokeel` into **Launch options**. Remove it again to have your mods back.

Read [Your saves](saves.md) first: saving without a mod can lose what that mod added. No copy of your saves is made while Keel is off.

## Remove Keel

1. Close the game.
2. If the folder `Voyage\Content\Paks\~keel` exists, delete it. It holds only links to the mods that brought content packs.
3. In `Voyage\Binaries\Win64`, delete `dsound.dll` and the folder `keel`.

The `keel` folder also holds your mods, their settings and the copies of your saves. Move `keel\state\saves` somewhere else first if you want to keep the copies.

The game is then exactly as before. Steam's **Verify integrity of game files** is not needed, and it does not remove Keel either.
