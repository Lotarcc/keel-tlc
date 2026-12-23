-- A second file. main.lua gets what this one returns with: local color = require "color"
local color = {}

-- "#ffd9a0" from settings.ini as the table the engine's functions want for a LinearColor
function color.parse(text)
    local r, g, b = text:match("^#(%x%x)(%x%x)(%x%x)")
    if not r then return { R = 1, G = 1, B = 1, A = 1 } end
    local function part(hex) return (tonumber(hex, 16) / 255) ^ 2.2 end -- the engine counts light, not screen values
    return { R = part(r), G = part(g), B = part(b), A = 1 }
end

return color
