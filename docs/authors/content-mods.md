# Content mods

New items and skills, new pictures and changes to the game's own data, from plain text files. No programming, no Unreal.

```
MyBatteries\
    mod.ini
    content\items.ini       any number of .ini files, any names
    textures\battery.png
```

## Add, change

```ini
# A copy of the game's battery with some things changed
[item DA_Consumable_MyBattery]
based_on = DA_Consumable_Battery
Name = Overcharged battery
Description = Four batteries and very little sense.
Icon = @textures/battery.png
Weight = 0.8
CraftTime = 8
Components = ((@DA_Consumable_Battery, 4))

# The skill that lets the player make it
[skill DA_Skill_MyBattery]
based_on = DA_Skill_Material_StainlessSteel
Name = Overcharging
Items = (@DA_Consumable_MyBattery)

# Something the game already has
[edit DA_Consumable_Battery]
MaxStackCount += 1
```

| Section | What it does |
|---|---|
| `[item Name]` | makes a new item |
| `[skill Name]` | makes a new skill |
| `[object Name]` | makes any other kind of data asset |
| `[edit Name]` | changes one that is there |

- **`based_on`** is the thing to copy. Everything you do not mention stays as in the original, so choose a close relative.
  `class = SomeClass` instead starts from an empty one.
- **Names** of new things may have letters, digits and `_`. Put your own word into them (`DA_Consumable_MyBattery`), so that
  they do not meet those of other mods. Do not change them later: saves refer to them.
- **`+=`** adds to a number, or appends to a list. Prefer it for `[edit]`: several mods can then change the same thing.
- **An edit is not permanent.** It is made each time the game starts, and is gone when the mod is.

## Finding names and values

With the game running and `keelctl.exe` at hand:

| Command | Shows |
|---|---|
| `keelctl info DA_Consumable_Battery` | every property of a thing, with its value in the form you can write in your file |
| `keelctl find VoyageItem 500` | the items that are loaded, at most 500. Any class name works |
| `keelctl content` | what became of your sections, and what went wrong |

The first line of `info` names the class in brackets, which you can give to `find`.

## Writing values

| Kind | Example |
|---|---|
| number, word, yes/no | `Weight = 0.8`, `Quality = Rare`, `bIsRecyclable = True` |
| text | `Name = Overcharged battery` |
| another asset | `@DA_Consumable_Battery` |
| an asset that is not loaded yet | `@/Game/Folder/Name.Name` |
| a picture of yours | `@textures/battery.png` |
| list | `(1, 2, 3)` |
| several values together | `(X=1, Y=2, Z=3)` |
| list of pairs | `((@DA_Consumable_Battery, 4), (@DA_Consumable_MyBattery, 2))` |

- Comments need their own line, starting with `#` or `;`.
- An indented line continues the one above.
- `@@` is a plain `@`. In texts (`Name`, `Description`) an `@` is always just that.
- A name with spaces goes into quotes: `@"textures/my battery.png"`.

Pictures can be `.png`, `.jpg`, `.tga`, `.bmp`, `.exr` or `.hdr`. Square ones of 256 x 256 with a transparent background suit
icons.

## Trying it

Content is read when the game starts. After a change, restart the game. Mistakes are in `keel\keel.log` with file and line,
and the **MODS** menu shows the first one.

Tell your players what happens to saves: a game that is saved **without** your mod loses the items it added. Skills stayed in
our tests. See [Saves](saves.md).

## Things made with Unreal

Meshes, materials, sounds and Blueprints from the Unreal editor go into `paks`:

1. Use Unreal Engine 5.8 and call the project `Voyage`, so that the paths match those of the game.
2. Cook with I/O Store on, and put your things into a chunk or a pak of their own.
3. Put the three files `.pak`, `.utoc` and `.ucas` into `paks`. **The game ignores a .pak without the other two** and does not
   say so; Keel does.

They can then be used as `@/Game/...` in content files, and with `keel::load("/Game/...")` in code. With paks present the game
shows a message about mods at the start. Changes to paks need a restart.
