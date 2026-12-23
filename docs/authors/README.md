# Making mods for Keel

Four kinds of mods, from easy to powerful. One mod can also mix them.

| You want to | Make a | You need |
|---|---|---|
| add items and skills, change numbers, names and pictures | [content mod](content-mods.md) | a text editor |
| react to what happens in the game, with a script | [Lua mod](lua.md) | a text editor |
| do anything the engine can do, at full speed, with models of your own | [C++ mod](native-mods.md) | the C++ build tools |
| bring things made in the Unreal editor | [pak folder](content-mods.md#things-made-with-unreal) | Unreal Engine 5.8 |

## Start here

- [Your first mod](getting-started.md)

## Every mod

- [mod.ini](mod-ini.md): name, version, and which other mods it needs
- [Settings](settings.md): let the player choose
- [Saves](saves.md): what your mod does to them, and how to be careful
- [Finding mistakes](debugging.md)
- [Pack and publish](packaging-and-publishing.md)

## C++

- [How C++ mods work](native-mods.md)
- [SDK reference](sdk-reference.md): every function, with a small example
- [Models and looks](models-and-looks.md): your own things in the style of the game
- [What stays compatible](compatibility-promise.md)

The [examples](../../examples) are small, complete mods. The headers, templates and examples are under the
[MIT-0 license](https://spdx.org/licenses/MIT-0.html): copy from them what you like, without naming anybody.
