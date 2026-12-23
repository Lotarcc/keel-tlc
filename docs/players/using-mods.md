# Using mods

## The Mods tab

**MODS** in the main menu of the game lists every mod with a switch. What you switch is saved at once.

- Mods made of code start and stop immediately.
- Mods that bring new content may need a restart of the game. Keel then says **Restart to finish**.
- If a mod has a problem, the list says so. Point at it to read the reason; it is also in `keel\keel.log`.

## Settings of a mod

If a mod has settings, there are three ways to change them.

- **In the game:** open **MODS**, then **Settings**, and pick the mod. Colours and texts can only be read there, not changed.
- **In Keel Manager:** pick the mod and change what you like.
- **With a text editor:** write your own values into `keel\config\<mod>.ini`. The mod's own `settings.ini` shows which ones there are: what is called `[speed.travel]` there is `travel = 600` below `[speed]` in your file. Do not change the mod's own files, because an update replaces them.

Changes work at once, also while the game runs. A few settings need a restart; they say so.

## Keel Manager

Keel Manager is a desktop program for people who like a window better than folders. Download `KeelManager-<version>.zip` from the [Releases page](https://github.com/Lotarcc/keel-tlc/releases), unpack it anywhere, and start `KeelManager.exe`. Keep the files of the download together.

It can:

- put Keel itself into the game, from its download;
- install a mod from an archive, and remove it again;
- switch mods on and off;
- show and change their settings;
- keep profiles: different sets of mods that you can switch between;
- make a copy of your saves and bring an older one back;
- check your installation, and pack the logs into one file for a bug report;
- look for new versions on GitHub and install them, if you allow it.

The manager is the only part of Keel that can go online. It is offline until you allow it on its updates page, which also says exactly what it asks for.

## The command line

`keelctl.exe` does the same from a terminal. It comes with Keel Manager.

| Command | What it does |
|---|---|
| `keelctl list` | shows your mods |
| `keelctl install <archive>` | installs a mod, or a new version of it |
| `keelctl enable <mod>`, `keelctl disable <mod>` | switches it on or off |
| `keelctl remove <mod>` | removes it; your settings for it are kept |
| `keelctl settings <mod>` | shows its settings; add a name and a value to change one |
| `keelctl profile` | shows your profiles; `save`, `use` and `delete` manage them |
| `keelctl saves` | shows the copies of your saves |
| `keelctl doctor` | looks for problems and says how to solve them |
| `keelctl report` | packs logs into one file for a bug report |
| `keelctl help` | shows everything |

If it cannot find the game, add `--game "<the Voyage folder that Steam opens>"`.

## Where everything is

All of it is in `Voyage\Binaries\Win64\keel`:

| Folder or file | What is in it |
|---|---|
| `mods` | one folder for each mod |
| `config` | your own settings; survives updates, and the removal of the mod |
| `data` | files that mods write |
| `state\saves` | copies of your saves |
| `keel.log` | what happened since the last start; `keel.log.prev` is the time before |
| `keel.ini` | options of Keel itself |
