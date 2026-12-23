# Your first mod

From nothing to a mod in the running game. The first way needs only a text editor. The second takes about ten minutes once
the C++ build tools are installed.

You need the game with [Keel installed](../players/install.md). Start it once and look for **MODS** in the main menu.

## With a text editor

1. Go to `Voyage\Binaries\Win64\keel\mods` in the game's folder and make a folder called `MyFirstMod`.
2. Put a file `mod.ini` into it:

   ```ini
   [mod]
   name = My first mod
   version = 0.1.0
   about = Greets me.
   ```

3. And a file `main.lua`:

   ```lua
   keel.on_ready(function()
       keel.notify("Hello from my first mod")
   end)
   ```

4. Start the game and load a save. The message appears.
5. Change the text while the game runs, and save the file. Keel loads it again at once.

That is a complete mod. Go on with [Lua mods](lua.md), or with [content mods](content-mods.md) if you would rather add items
than write a script.

## With C++

### 1. Get the tools

- **The compiler.** Install the [Build Tools for Visual Studio](https://visualstudio.microsoft.com/downloads/#build-tools-for-visual-studio-2022)
  and choose **Desktop development with C++**. The full Visual Studio works, too. CMake comes with both.
- **The SDK.** Download `keel-sdk-<version>.zip` from the [Releases page](https://github.com/Lotarcc/keel-tlc/releases) and
  unpack it, for example to `C:\keel-sdk`. The path in the next steps must be the folder that has `include` in it.

### 2. Make the mod

Open **x64 Native Tools Command Prompt for VS** from the Start menu. In it, go to a folder for your work and type:

```
powershell -ExecutionPolicy Bypass -File C:\keel-sdk\sdk\templates\new-mod.ps1 MyFirstCppMod
```

You now have a folder `MyFirstCppMod`:

| File | What it is |
|---|---|
| `src\MyFirstCppMod.cpp` | the code |
| `mod.ini` | name, version, author |
| `settings.ini` | what the player can change |
| `CMakeLists.txt` | how it is built |
| `.github\workflows\build.yml` | builds and publishes it on GitHub, if you like |

If you have `keelctl.exe`, `keelctl new MyFirstCppMod` does the same.

### 3. Build it and put it into the game

```
cmake -S MyFirstCppMod -B MyFirstCppMod\build -A x64 -DKEEL_SDK=C:\keel-sdk
cmake --build MyFirstCppMod\build --config Release --target MyFirstCppMod-install
```

The first line is needed only once. If the game is not in Steam's own folder, add
`"-DKEEL_GAME=D:\Games\steamapps\common\Voyage"` to it.

### 4. Try it

Start the game, load a save and press **F7**: a message says where you are. Then change something in the .cpp file, for
example the text, and run the second line again. The running game takes the new version within a few seconds.

If nothing happens, look into `keel\keel.log`. [Finding mistakes](debugging.md) helps with the rest.

### 5. Understand it

The code of the template, a little shorter:

```cpp
#include <keel/input.hpp>
#include <keel/world.hpp>

static keel::Key where{"keys.where", "F7"}; // a key the player can change

KEEL_MOD { // runs once, when the mod is loaded
    keel::on_tick([](float) { // runs in every frame
        if (!where.pressed()) return;
        auto player = keel::player();
        if (!player) return; // the main menu
        auto at = keel::location(player.pawn);
        keel::notify("Your height is " + std::to_string((int)at.z));
    });
}
```

There is nothing to clean up here. When the mod is switched off or built again, Keel takes out its callbacks.

Next: [how C++ mods work](native-mods.md), then the [examples](../../examples).
