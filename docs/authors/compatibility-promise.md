# What stays compatible

So that you know what you can build on, and players do not lose mods with every update.

## The promise

**A mod built today runs in every later Keel with the same API version, without being built again.** The API version is 1, the
number `KEEL_API_VERSION` in `keel_api.h`.

While it is 1:

- functions are only added to the table, at its end; none is removed or changes its meaning;
- the structs of `keel_api.h` keep their size and layout;
- what `mod.ini`, `settings.ini` and content files mean today, they keep meaning;
- the names in the Lua table `keel` stay.

If it ever becomes 2, an old mod is not started, and the player reads why. That is a last resort.

This is a public beta, version 0.9. We mean the promise already now, but if something in it turns out to be a bad mistake before
1.0, we will correct it, and say so at the top of the [changelog](../../CHANGELOG.md).

## The headers may change

`keel.hpp` and the other `.hpp` files become part of your DLL. What you have built is never affected by a new SDK. When you
build with a newer SDK, we try to keep your source working and note in the changelog what does not. Everything in
`keel::detail` is not for you: it changes without notice.

## Using something newer

Say the oldest Keel your mod works with, and an older one will not start it:

```ini
keel = 0.9
```

Or look for the function, and do without it in an older Keel:

```cpp
if (KEEL_HAS(keel::api, notify))
    keel::notify("Done");
else
    keel::log("Done");
```

An SDK with a higher number builds mods for a higher Keel only if you use what is new in it.

## Without C++

`keel_api.h` is plain C. Anything that can make a 64-bit Windows DLL can be a mod: it exports `keel_mod_api`, which returns the
API version, and `keel_mod_load`, which gets the table and returns 0. `keel_mod_unload` is optional.

```c
#include <keel/keel_api.h>

__declspec(dllexport) uint32_t keel_mod_api(void) { return KEEL_API_VERSION; }
__declspec(dllexport) int keel_mod_load(const KeelApi* api, KeelMod* self) {
    api->log(self, KEEL_LOG_INFO, "hello from C");
    return 0;
}
```

In a language of your own, mind the rules at the top of the file: only `log` and `post` from other threads, and no exceptions
through a callback.

## The game

Nobody can promise anything for the game. Its updates may rename or remove what your mod uses. Keel checks at each start that
the engine still looks as expected, and does nothing if it does not. Your mod then sees a missing class or property as a
`keel::Error` in the log. The parts of the engine itself (`K2_GetActorLocation` and the like) hardly ever change; the game's own
classes do.

Mods that look into memory by offsets, or detour code with `find_pattern`, are on their own: test them after every update.
