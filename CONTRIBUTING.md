# Contributing to Keel

Thank you for looking. Bug reports, corrections to the documentation, tests on other systems and code are all welcome.
Please keep to the [code of conduct](CODE_OF_CONDUCT.md).

Keel is unofficial, and so is everything here. Do not ask the developers of the game for help with it.

## Without writing code

- **Report a problem** with the [form](https://github.com/Lotarcc/keel-tlc/issues/new/choose). A log and the steps to repeat it matter most.
- **Say what works.** Epic, the demo, Linux and Steam Deck, and use next to other mod tools are all untested.
- **Fix a text.** If a page confused you, it will confuse others.

Security problems go [here](SECURITY.md), not into a public issue.

## Build

You need:

- Windows 10 or 11 and [PowerShell 7](https://learn.microsoft.com/powershell/scripting/install/installing-powershell-on-windows)
- [Visual Studio 2022 or its Build Tools](https://visualstudio.microsoft.com/downloads/) with **Desktop development with C++**
- the [.NET SDK](https://dotnet.microsoft.com/download), version 8 or newer, only for Keel Manager

You do not need the game to build, or to run the tests.

```powershell
./build.ps1                      # everything, into build/out
./build.ps1 -Test                # builds and runs the offline tests
```

Without the .NET SDK, `./build.ps1` leaves Keel Manager out and says so. The checks on GitHub also run these:

```powershell
./build.ps1 -WarningsAsErrors                    # a warning counts as an error
./tests/headers.ps1                              # every header of the SDK compiles by itself
dotnet run --project src/gui/tests -c Release    # the tests of Keel Manager
./sdk/check.ps1                                  # the SDK, its templates and the C++ samples in the documentation
```

To try it in your own game, close the game and run `./install.ps1`. `./install.ps1 -Uninstall` removes Keel again; your mods, their settings and the copies of your saves stay.
`./build.ps1 -Mod HelloKeel` builds one mod and copies it into the game. A running game loads the new version by itself.

[How Keel works inside](docs/contributing/architecture.md) shows where things are.

## Testing in the game

The offline tests cover what can be tested without the game. Anything that touches the engine must also be tried in the game, and the pull request must say so: which game build, what you did, what you saw.

Use saves you can lose. `./tests/tools/saves.ps1 backup <new folder>` copies your saves, `./tests/tools/saves.ps1 profile <that folder>` makes a separate profile from the copy, and `./tests/tools/game.ps1 start -TestProfile` starts the game with it.

## Code

- C++20, 4 spaces, 120 columns, formatted with clang-format and the `.clang-format` in this repository. Match the code around yours.
- Comments say why, not what.
- Text that a player can see is plain and short: what happened, and what to do.
- `include/keel/keel_api.h` is a promise to mods that are already out there. The table only grows at its end, and nothing in it changes meaning.
- If Keel does not understand something in the game, it stops and says so. It never guesses.
- No new dependency without talking about it first. Everything in `third_party` stays as its authors published it.
- Keel does not go online. That is not going to change.

Small pull requests are read sooner. For anything large, open an issue first, so that nobody works for nothing.

## What must never be in this repository

This is the one rule without exceptions, because it protects everybody who works on this.

- **No files of the game**, not even one picture or sound, extracted, converted or partly. Refer to them by path: `/Game/...`.
- **No dumps**: no generated headers, mappings, object lists or decompiled code of the game.
- **No engine source code.** Unreal's licence does not allow it here, not even a few lines in a comment.
- **No saves, crash dumps or logs** with somebody's data in them.
- **Say where an offset came from.** Whoever adds an offset, a size or an index into the engine's structures writes in the pull request how they found it, for example "compiled the public headers of 5.8 and printed `offsetof`" or "seen in the running game with a debugger", and adds a check that stops Keel when it no longer fits.
- Models, pictures and sounds in examples must be your own or have a licence that allows this. Say which.

## AI tools

Most of the code was written with AI tools. The project is directed, reviewed and tested in the game by its maintainer; the source, the tests and the build are open so that you can judge the result yourself.

You may use such tools too. You answer for what you send: you have read it, you understand it, and you have tested it.

## Licence

Your contribution is under the licence of the file it goes into: [MIT](LICENSE), or [MIT-0](include/LICENSE) for the SDK headers, templates and examples. By sending it you say that you are allowed to do that. There is no contract to sign.

## Making a release

For maintainers.

1. Set the version in `include/keel/version.h` and in `sdk/templates/cpp/CMakeLists.txt` (`KEEL_SDK_VERSION`), and give it a section with a date in `CHANGELOG.md`.
2. Merge that to `main` and wait until the checks are green.
3. Push a tag: `v` and the version, for example `v0.9.0`.
4. GitHub builds and tests it again, records where the files came from, and prepares a draft with the text from the changelog.
5. Download the files of the draft, try them in the game, then publish the draft by hand.
6. Mods come after Keel. The [dock crane](https://github.com/Lotarcc/keel-dock-crane) and mods made from the C++ template download the SDK of a published release; a draft cannot be downloaded. For the crane, put the SHA-256 of `keel-sdk-<version>.zip` from the published `SHA256SUMS` into its `build.ps1`. This is also the order of the very first releases.

`./tools/release.ps1` makes the same files on your own PC from a finished build, to have a look at them.

A copy to Nexus Mods is optional and off. It needs the repository variable `NEXUS_UPLOAD` set to `true`, the variables `NEXUS_FILE_ID_KEEL` and `NEXUS_FILE_ID_MANAGER`, and an environment called `nexus` that has a required reviewer and the secret `NEXUSMODS_API_KEY`. It starts when the draft is published and waits for that reviewer.
