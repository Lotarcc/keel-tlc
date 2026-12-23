# mod.ini

Says what your mod is and what it needs. It lies at the top of the mod's folder.

```ini
[mod]
name = Dock lights
version = 1.2.0
author = Your name
about = Lamps at the dock that switch themselves on at night.
homepage = https://github.com/you/DockLights
license = MIT
keel = 0.9
requires = LampKit >= 1.2 < 2
update = github:you/DockLights
```

A line that starts with `#` or `;` is a comment. A comment behind a value does not work: it would become part of the value.

## The entries

Everything is optional, but give at least a name, a version and an author.

| Entry | What it means |
|---|---|
| `name` | What the player reads. Without it, the folder's name. |
| `version` | `1.2.3`, or `1.2.3-beta.1` for a preview. See [version numbers](packaging-and-publishing.md#version-numbers). |
| `author` | Your name, as you want to be called. |
| `about` | One or two sentences: what does the player get? |
| `homepage` | Where to read more and report problems. |
| `license` | How others may use your work, for example `MIT`. |
| `id` | Only as a safeguard: it must be equal to the folder's name. |
| `keel` | The oldest Keel it works with. An older one does not start the mod, and says why. |
| `game` | The newest game build you tested, such as `0.12.0.656598`. Shown to the player, nothing more. |
| `requires` | Mods that must be there. |
| `conflicts` | Mods that must not run at the same time. |
| `after` | Mods to load before this one, if they are there. |
| `priority` | A number; lower loads first. 100 without it. |
| `actor` | For Blueprint mods: actors of your paks that appear by themselves in every world, `/Game/MyMod/BP_Start.BP_Start_C`. Separate several with commas. Not needed for `/Game/Mods/Name/ModActor` in `Name.pak`, the way DML and UE4SS have it: that one starts without an entry. |
| `update` | Where new versions are: `github:owner/repository` or `nexus:123` with the number of the mod's page. |

## The id

The id of a mod is the name of its folder. Other mods, profiles and the player's settings use it, so **never change it** once
the mod is out. Up to 60 characters; use English letters, digits and `_`. Keel refuses a name with a comma or one of
`= ; # [ ]` in it. A DLL must have the same name: `DockLights\DockLights.dll`.

## Needing other mods

```ini
requires = LampKit >= 1.2 < 2, WeatherReport
conflicts = OldLights
after = BigDock
```

- Separate mods with commas. Limits are `>=`, `>`, `<=`, `<` and `=`; several can stand behind each other.
- A mod that is needed is loaded first. If it is missing, switched off or has the wrong version, your mod does not run, and
  the player reads why.
- Of two mods that conflict, the one that would load first runs.
- `after` changes only the order. Use it when your mod works without the other one, but must come behind it.
- `priority` decides among mods that do not know each other. It also decides who sees a hooked call first. Most mods should
  leave it out.

`keelctl check <folder>` tells you about mistakes in the file.
