# Your saves

## Keel keeps copies

When the game starts and your saves have changed since the last time, Keel copies them to

```
Voyage\Binaries\Win64\keel\state\saves\Saved\<date and time>
```

It keeps the last 5 copies and deletes older ones. You can change the number in `keel\keel.ini`. It counts from the next start of the game:

```ini
[keel]
save_backups = 5
```

Some copies are set apart, so that ordinary playing does not push them out:

| The name ends with | When it was made | How long it stays |
|---|---|---|
| nothing, only date and time | at the start of the game, after your saves changed | the last 5 |
| `_before-mods-changed` | the copy from before a mod went away, or from before Keel stopped because it did not know the game version | the last 5 of these |
| `_by-hand` | by you, see [below](#make-a-copy-yourself), or before a restore | until you delete it |

**To keep a copy for good, rename its folder**, for example to `2026-12-24_18-30-00 before the storm`. Keel only ever deletes folders that have exactly the names it gives itself. Leave the date at the front, then Keel Manager still lists it.

## What a mod can do to a save

- **Mods with new items or skills:** if you load a save while such a mod is off, and save again, its items are gone from that save. Switching the mod on again does not bring them back.
- **Mods that move things**, like the dock crane: what they moved stays moved only while the mod is on. After you switch such a mod on again, load your save again before you save.
- **Mods that only change behaviour** usually leave nothing in a save. The page of a mod should say so.

So before you remove a mod you used for a while, make a copy, or be ready to go back to one.

## Go back to an older save

With Keel Manager: close the game, open the saves page, pick a copy and restore it.

With the command line: `keelctl saves` lists the copies, `keelctl saves restore <name>` brings one back. Put a name with spaces into quotes.

By hand:

1. Close the game.
2. Press Windows+R, type `%LOCALAPPDATA%\Voyage\Saved` and press Enter.
3. Rename `SaveGames` to `SaveGames_old`, so that nothing is lost.
4. Make a new folder called `SaveGames` and copy the contents of the backup folder into it.
5. Start the game. If it works, you can delete `SaveGames_old`.

Steam may say that your local saves and those in the Steam Cloud differ, and ask which to keep. Choose the ones on this computer.

## Make a copy yourself

In Keel Manager, or with `keelctl saves backup`. Copying the `SaveGames` folder somewhere else is just as good.
Keel's copies are on the same disk as the game, so they do not protect you from a broken disk.
