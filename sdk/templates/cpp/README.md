# @NAME@

A mod for [The Last Caretaker](https://store.steampowered.com/app/1783560/), made with [Keel](https://github.com/Lotarcc/keel-tlc).

What it does: press F7 to see where you are. Replace this with your own words.

## Install

Install Keel first. Then unpack the zip into the game's folder, or give it to Keel Manager.

## Build

You need the C++ build tools of Visual Studio 2022 or newer, with CMake.

```
cmake -B build -A x64
cmake --build build --config Release --target @NAME@-install
```

`@NAME@-install` puts the mod into the game, `@NAME@-zip` makes the archive for other people. The Keel SDK is downloaded
the first time; to use an unpacked one, add `-DKEEL_SDK=<its folder>` to the first line. If the game is not in Steam's own
library, add `-DKEEL_GAME=<.../steamapps/common/Voyage>`.

A tag such as `v0.1.0` on GitHub builds the zip and attaches it to a release. It must be the version in `mod.ini`.

## License

Say here how others may use your code, and put the full text into a file called LICENSE.
