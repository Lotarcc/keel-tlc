-- A tour of Lua mods. Change something while the game runs and save the file: it is loaded again at once.
-- Everything the table 'keel' offers is described in docs/authors/lua.md.
local color = require "color"

local lamps = {}

-- 1. Things of the game are objects. Read and write their properties with a dot, call their functions with a colon.
local function where()
    local player = keel.player()
    if not player then return end -- in the main menu there is none
    return player:K2_GetActorLocation() -- a table: {X = 1, Y = 2, Z = 3}, in centimetres
end

-- 2. Making something. keel.own takes it away when this mod is switched off or loaded again.
local function put_lamp()
    local at = where()
    if not at then return end
    at.Z = at.Z + 100
    local lamp = keel.own(keel.spawn("PointLight", { location = at }))
    local light = lamp.PointLightComponent
    light:SetMobility("Movable") -- first, because the engine does not change lights that may not move
    light:SetIntensity(keel.config("lamp.brightness", 5000))
    light:SetAttenuationRadius(1000)
    light:SetLightColor(color.parse(keel.config("lamp.color", "#ffffff")), true)
    lamps[#lamps + 1] = lamp
    keel.notify("Lamps: " .. #lamps)
end

local function take_lamp()
    local lamp = table.remove(lamps)
    -- Objects can disappear at any time, for example with a map change. valid() tells.
    if keel.valid(lamp) then lamp:K2_DestroyActor() end
end

-- 3. Keys and settings. The player can choose another key while the game runs, so this is done again after every change.
local waiting = {}
local function settings_changed()
    for _, id in ipairs(waiting) do keel.remove(id) end
    local key = keel.config("keys.lamp", "F8")
    waiting = { keel.on_key(key, put_lamp), keel.on_key(key, take_lamp, "ctrl") }
    for _, lamp in ipairs(lamps) do
        if keel.valid(lamp) then lamp.PointLightComponent:SetIntensity(keel.config("lamp.brightness", 5000)) end
    end
end
settings_changed()
keel.on_config(settings_changed)

-- 4. Starting. This file runs as soon as the mod is loaded, often before there is a world. on_ready waits for the player.
keel.on_ready(function()
    lamps = {} -- they stayed behind in the old world
    keel.log("the player is", keel.class_name(keel.player()))
end)

-- 5. Time. Values that keel.remember keeps are still there after the script was loaded again, until the game ends.
local walked, last = keel.recall("walked") or 0, nil
keel.every(1, function()
    local at = where()
    if at and last then
        local step = math.sqrt((at.X - last.X) ^ 2 + (at.Y - last.Y) ^ 2)
        if step < 2000 then walked = walked + step end -- more than that in a second was no walk
    end
    last = at
end)
keel.on_unload(function() keel.remember("walked", walked) end)

-- 6. A command for "keelctl hellolua", handy for trying things out. It needs developer = true in keel.ini.
keel.command("hellolua", "how far you have walked", function()
    return string.format("%.0f metres", walked / 100)
end)

-- 7. Hooks run when the game calls one of its functions. This one only counts hits on things that can break. It could also
-- change them (call.Damage = 0) or keep them from happening (call:skip()).
local hits = 0
keel.hook("VoyageDestructibleObjectComponent.TakeDamage", function(call)
    hits = hits + 1
    if hits % 10 == 1 then keel.log("hit number", hits, "damage", call.Damage) end
end)
