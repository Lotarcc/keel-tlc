# Is it safe?

## Keel itself

- It changes no file of the game. Everything it adds is `dsound.dll`, the `keel` folder, and links in `Voyage\Content\Paks\~keel` when a mod brings content packs.
- It works inside the running game: it reads the game's data, listens to what happens and passes that on to mods.
- It never goes online. Only the separate Keel Manager can, and only after you allow it.
- When it does not recognise the game version, it stops and leaves the game alone. Mods with `.pak` files are still loaded then, because the game itself reads them.
- The source is open, and the downloads are built from it by GitHub, not on somebody's PC.

## Mods

What a mod is able to do depends on what it is made of. You can see that in its folder.

| The mod has | What it can do |
|---|---|
| only `.ini` files and pictures | change the game's data. It contains no program. |
| `paks` | bring content made with Unreal, which can include game logic. That logic can call the engine's functions, like a script. |
| `main.lua` | run a script inside the game. Lua in Keel has no functions for files and programs, except to read files in the mod's own folder. But a script can call the engine's functions, and **some of those write files, open web pages or change your saves.** |
| a `.dll` | **anything you can do on your PC.** It is an ordinary program. Keel cannot limit it. |

So a Lua mod can do much less than a `.dll`, but it is not harmless. It is a text file: you, or somebody you ask, can read what it does. For every mod: get it from the place its author names, prefer mods with open source, and be careful with a `.dll` nobody else has tried.

## Check your download

Take Keel only from its [Releases page](https://github.com/Lotarcc/keel-tlc/releases) or from pages that this page links to.

Each release has a file `SHA256SUMS`. To compare, open PowerShell in your download folder and type:

```powershell
Get-FileHash .\Keel-0.9.0.zip
```

The long number must be the one in `SHA256SUMS`. Upper and lower case do not matter.

If you have the [GitHub command line](https://cli.github.com), this checks that the file was really built by GitHub from this source:

```powershell
gh attestation verify .\Keel-0.9.0.zip --repo Lotarcc/keel-tlc
```

## Antivirus

Keel starts through a file called `dsound.dll` and changes how the game works in memory. Harmful programs use the same methods, so an antivirus may be suspicious.

1. Check your download as shown above.
2. If it is the real file and only one or two programs complain, it is most likely a false alarm. Report it to the maker of your antivirus; most have a form for that.
3. If you decide to trust it, allow only the file that was reported. Do not switch the antivirus off.
4. If you are not sure, leave it. [Open an issue](https://github.com/Lotarcc/keel-tlc/issues/new/choose) with the name of the antivirus and the exact message.

## Smart App Control

Smart App Control is a part of Windows 11 that blocks programs which Microsoft does not know and which are not signed. Keel is not signed yet, so it can be blocked. The game then starts as if Keel were not there, or you see a message from Windows.

Microsoft offers [no exception for a single program](https://support.microsoft.com/en-us/windows/security/threat-malware-protection/smart-app-control-frequently-asked-questions): it is on for everything or off for everything. That is your decision. A mod for a game is not a strong reason to switch off protection for your whole PC, and we do not ask you to.

You can see whether it is on in **Windows Security**, **App & browser control**, **Smart App Control settings**.

## Found a security problem?

Please [report it privately](../../SECURITY.md).
