# When something goes wrong

Start with the log. Open `Voyage\Binaries\Win64\keel\keel.log` with a text editor and read the last lines. Most problems are explained there in a sentence.
With Keel Manager or `keelctl doctor` you can let Keel look for problems itself.

## There is no MODS in the main menu

1. Is there a `keel.log` in the `keel` folder?
   - **No:** Keel was not started. Check that `dsound.dll` is in `Voyage\Binaries\Win64`, right next to the game's `.exe`, and that `-nokeel` is not in the launch options. Then look whether your [antivirus](safety.md#antivirus) or [Smart App Control](safety.md#smart-app-control) blocked it.
   - **Yes:** read its last lines.
2. The log says **stopped, the game is untouched**: Keel does not know this version of the game. See [After a game update](#after-a-game-update).
3. The log says **safe mode**: the last start failed before Keel could tell which mod it was, so this time no mod was started. Close the game and start it again. If it happens again, switch off the mod you added last.

## After a game update

If Keel does not recognise the new version of the game, it stops before it changes anything. If you have mods, a window tells you once for each game version.

- Your items and moved things from mods are missing for now. **Do not save in a game you play with mods**: what they added would be lost. Keel sets the copy of your saves from before apart, so that later copies do not push it out. [Where the copies are](saves.md).
- Mods with `.pak` files are still loaded, because the game itself reads them. To play without them too, switch them off with Keel Manager or `keelctl disable <mod>`, or add `-nokeel` to the launch options in Steam.
- Look for a newer Keel on the [Releases page](https://github.com/Lotarcc/keel-tlc/releases), and update it as [described here](install.md#update).

## A mod does not work

- Is it on in the Mods tab? Does it say **problem**? The reason is in the log.
- Is it in the right place? It must be `keel\mods\<mod>\`, with its files directly in there, not one folder deeper.
- Does it need another mod or a newer Keel? The log says so.
- Is it made for Keel at all? Mods for UE4SS or DML [do not run in Keel](other-mod-tools.md).

## The game crashes

If a mod was at work when the game died, Keel switches that mod off at the next start and writes the reason in the log. You can switch it on again whenever you like.

If it keeps crashing:

1. Add `-nokeel` to the launch options in Steam and start the game. Do not save in a game you play with mods; what they added [would be lost](saves.md). A new game is best for this test.
2. If it still crashes, it is not Keel. Remove `dsound.dll` too, to be sure, and then ask the developers of the game.
3. If it does not crash, take `-nokeel` away, switch all mods off, and switch them on one by one.

## The game is slower

Switch mods off one by one to find out which one it is. Mods with their own camera picture or many effects cost the most.
When the game runs, `keelctl perf` shows how much time Keel and each mod take.

## Things are missing from my save

Perhaps you saved while a mod was off. [You can go back to an older copy](saves.md#go-back-to-an-older-save).

## Tell us

- About Keel: [open an issue here](https://github.com/Lotarcc/keel-tlc/issues/new/choose).
- About a mod: tell its author. Many mods have a homepage in their `mod.ini`.
- Never to the developers of the game while mods are installed. They do not support modded games.

Add the report that Keel Manager or `keelctl report` makes. It leaves out your user name, but look into it before you send it. A report without the log usually cannot be solved.
