-- Saved changes to this file are loaded into the running game at once. Mistakes are written to keel.log.
keel.log("hello from @NAME@")

local function where_am_i()
    local player = keel.player()
    if not player then return end -- the main menu
    local at = player:K2_GetActorLocation()
    keel.notify(string.format("You are at %.0f, %.0f, %.0f", at.X, at.Y, at.Z), keel.config("message.seconds", 4))
end

-- the player may choose another key while the game runs
local waiting
local function listen()
    if waiting then keel.remove(waiting) end
    waiting = keel.on_key(keel.config("keys.where", "F7"), where_am_i)
end
listen()
keel.on_config(listen)
