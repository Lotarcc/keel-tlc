// require "keel.ue4ss": familiar names for people who come from UE4SS. A help for moving simple scripts, not UE4SS.
#pragma once

namespace script {
inline constexpr const char ue4ss_module[] = R"lua(
local keel = keel
local M = {}

-- What UE4SS calls RemoteUnrealParam: a value that is read with :get() and written with :set().
local Param = {}
Param.__index = Param
function Param:get() return self.call[self.key] end
function Param:set(value) self.call[self.key] = value end
Param.Get, Param.Set = Param.get, Param.set
local function param(call, key) return setmetatable({ call = call, key = key }, Param) end
local function arguments(call)
    local list = {}
    for i = 1, #call do list[i] = param(call, i) end
    return param(call, "self"), table.unpack(list)
end

-- As in UE4SS, the first function runs before the game's for paths that begin with /Script/ (and the second one after it),
-- and after it for everything else. A result that is not nil becomes the result of the game's function.
function M.RegisterHook(path, first, second)
    local id
    if path:sub(1, 8) == "/Script/" then
        local result
        id = keel.hook(path, function(call) result = first(arguments(call)) end, function(call)
            local r = result
            result = nil
            if r ~= nil then call.result = r end
            if second then
                r = second(arguments(call))
                if r ~= nil then call.result = r end
            end
        end)
    else
        id = keel.hook_after(path, function(call)
            local r = first(arguments(call))
            if r ~= nil then call.result = r end
        end)
    end
    return id, id
end
function M.UnregisterHook(path, id) keel.remove(id) end

M.ModifierKey = { SHIFT = "shift", CONTROL = "ctrl", ALT = "alt" }
M.Key = {
    LEFT_MOUSE_BUTTON = 0x01, RIGHT_MOUSE_BUTTON = 0x02, MIDDLE_MOUSE_BUTTON = 0x04, XBUTTON_ONE = 0x05, XBUTTON_TWO = 0x06,
    BACKSPACE = 0x08, TAB = 0x09, RETURN = 0x0D, PAUSE = 0x13, CAPS_LOCK = 0x14, ESCAPE = 0x1B, SPACE = 0x20,
    PAGE_UP = 0x21, PAGE_DOWN = 0x22, END = 0x23, HOME = 0x24,
    LEFT_ARROW = 0x25, UP_ARROW = 0x26, RIGHT_ARROW = 0x27, DOWN_ARROW = 0x28, INS = 0x2D, DEL = 0x2E,
    MULTIPLY = 0x6A, ADD = 0x6B, SUBTRACT = 0x6D, DECIMAL = 0x6E, DIVIDE = 0x6F, NUM_LOCK = 0x90, SCROLL_LOCK = 0x91,
    OEM_ONE = 0xBA, OEM_PLUS = 0xBB, OEM_COMMA = 0xBC, OEM_MINUS = 0xBD, OEM_PERIOD = 0xBE, OEM_TWO = 0xBF, OEM_THREE = 0xC0,
    OEM_FOUR = 0xDB, OEM_FIVE = 0xDC, OEM_SIX = 0xDD, OEM_SEVEN = 0xDE,
}
for i, name in ipairs { "ZERO", "ONE", "TWO", "THREE", "FOUR", "FIVE", "SIX", "SEVEN", "EIGHT", "NINE" } do
    M.Key[name] = 0x2F + i
    M.Key["NUM_" .. name] = 0x5F + i
end
for c = 65, 90 do M.Key[string.char(c)] = c end
for i = 1, 24 do M.Key["F" .. i] = 0x6F + i end

function M.RegisterKeyBind(key, modifiers, f)
    if type(modifiers) == "function" then modifiers, f = {}, modifiers end
    return keel.on_key(key, f, table.concat(modifiers, "+"))
end

M.FindFirstOf = keel.find_first
M.StaticFindObject = keel.find
function M.FindAllOf(class)
    local all = keel.find_all(class)
    if #all > 0 then return all end
end

M.ExecuteInGameThread = keel.next_frame
function M.ExecuteWithDelay(milliseconds, f) return keel.after(milliseconds / 1000, f) end
function M.LoopAsync(milliseconds, f)
    local id
    id = keel.every(milliseconds / 1000, function()
        if f() == true then keel.remove(id) end
    end)
    return id
end

for name, value in pairs(M) do _G[name] = value end
return M
)lua";
} // namespace script
