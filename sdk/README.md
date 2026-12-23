# Keel SDK

For making C++ mods for The Last Caretaker with [Keel](https://github.com/Lotarcc/keel-tlc). Lua and content mods need nothing
from here but a text editor; their templates are included all the same.

| Folder | What is in it |
|---|---|
| `include/keel` | the headers |
| `sdk/cmake` | the CMake package with `keel_add_mod` |
| `sdk/templates` | a mod to start from: `cpp`, `lua` and `content` |
| `docs/authors` | the documentation; begin with `getting-started.md` |

## Start a mod

```
powershell -ExecutionPolicy Bypass -File sdk\templates\new-mod.ps1 MyMod -In C:\my-mods
```

It prints how to build it. `keelctl new MyMod` does the same.

## In a project of your own

```cmake
cmake_minimum_required(VERSION 3.21)
project(MyMod LANGUAGES CXX)
find_package(Keel 0.9 CONFIG REQUIRED PATHS "C:/keel-sdk/sdk" NO_DEFAULT_PATH)
keel_add_mod(MyMod SOURCES src/MyMod.cpp ASSETS model)
```

`MyMod` builds the folder, `MyMod-install` puts it into the game, `MyMod-zip` packs it for other people. The comments at the
top of `sdk/cmake/KeelConfig.cmake` explain the rest. Without CMake: C++20, x64, `/EHsc /utf-8 /permissive- /Zc:preprocessor
/MT`, and `include` on the include path.

## License

The headers, the templates and the examples are under MIT-0: use them for anything, without naming anybody. Your mod is
yours.
