-- Lunar emulation: instances and drawing surfaces.
-- Loaded from prelude.d after prelude.lua. Replaces the stub versions of the
-- instances and drawing APIs below. Pure Lua state: no host calls, no network.

local G = _G

local function clamp01(value)
    local v = tonumber(value) or 0
    if v < 0 then return 0 end
    if v > 1 then return 1 end
    return v
end

local function toNumber(value, fallback)
    local v = tonumber(value)
    if v == nil then return fallback end
    return v
end

-- ------------------------------------------------------------------ vectors
local Vector2MT = {}

Vector2MT.__type = "Vector2"

function Vector2MT.__tostring(self)
    return string.format("%.3f, %.3f", toNumber(rawget(self, "X"), 0), toNumber(rawget(self, "Y"), 0))
end

function Vector2MT.__eq(a, b)
    return rawget(a, "X") == rawget(b, "X") and rawget(a, "Y") == rawget(b, "Y")
end

function Vector2MT.__add(a, b)
    return Vector2.new((a.X or 0) + (b.X or 0), (a.Y or 0) + (b.Y or 0))
end

function Vector2MT.__sub(a, b)
    return Vector2.new((a.X or 0) - (b.X or 0), (a.Y or 0) - (b.Y or 0))
end

function Vector2MT.__mul(a, b)
    if type(a) == "number" then return Vector2.new(a * (b.X or 0), a * (b.Y or 0)) end
    if type(b) == "number" then return Vector2.new((a.X or 0) * b, (a.Y or 0) * b) end
    return Vector2.new((a.X or 0) * (b.X or 0), (a.Y or 0) * (b.Y or 0))
end

function Vector2MT.__div(a, b)
    if type(b) == "number" then
        if b == 0 then return Vector2.new(0, 0) end
        return Vector2.new((a.X or 0) / b, (a.Y or 0) / b)
    end
    return Vector2.new((a.X or 0) / (b.X or 1), (a.Y or 0) / (b.Y or 1))
end

function Vector2MT.__unm(a)
    return Vector2.new(-(a.X or 0), -(a.Y or 0))
end

function Vector2MT:Lerp(other, alpha)
    alpha = toNumber(alpha, 0)
    return Vector2.new(
        (self.X or 0) + ((other.X or 0) - (self.X or 0)) * alpha,
        (self.Y or 0) + ((other.Y or 0) - (self.Y or 0)) * alpha
    )
end

function Vector2MT:Dot(other)
    return (self.X or 0) * (other.X or 0) + (self.Y or 0) * (other.Y or 0)
end

Vector2MT.__index = function(self, key)
    if key == "Magnitude" then
        local x = rawget(self, "X") or 0
        local y = rawget(self, "Y") or 0
        return math.sqrt(x * x + y * y)
    end
    if key == "Unit" then
        local x = rawget(self, "X") or 0
        local y = rawget(self, "Y") or 0
        local m = math.sqrt(x * x + y * y)
        if m == 0 then return Vector2.new(0, 0) end
        return Vector2.new(x / m, y / m)
    end
    return Vector2MT[key]
end

Vector2 = {
    zero = setmetatable({ X = 0, Y = 0 }, Vector2MT),
    one = setmetatable({ X = 1, Y = 1 }, Vector2MT),
    new = function(x, y)
        return setmetatable({ X = toNumber(x, 0), Y = toNumber(y, 0) }, Vector2MT)
    end,
}

local Vector3MT = {}

Vector3MT.__type = "Vector3"

function Vector3MT.__tostring(self)
    return string.format(
        "%.3f, %.3f, %.3f",
        toNumber(rawget(self, "X"), 0),
        toNumber(rawget(self, "Y"), 0),
        toNumber(rawget(self, "Z"), 0)
    )
end

function Vector3MT.__eq(a, b)
    return rawget(a, "X") == rawget(b, "X")
        and rawget(a, "Y") == rawget(b, "Y")
        and rawget(a, "Z") == rawget(b, "Z")
end

function Vector3MT.__add(a, b)
    return Vector3.new((a.X or 0) + (b.X or 0), (a.Y or 0) + (b.Y or 0), (a.Z or 0) + (b.Z or 0))
end

function Vector3MT.__sub(a, b)
    return Vector3.new((a.X or 0) - (b.X or 0), (a.Y or 0) - (b.Y or 0), (a.Z or 0) - (b.Z or 0))
end

function Vector3MT.__mul(a, b)
    if type(a) == "number" then
        return Vector3.new(a * (b.X or 0), a * (b.Y or 0), a * (b.Z or 0))
    end
    if type(b) == "number" then
        return Vector3.new((a.X or 0) * b, (a.Y or 0) * b, (a.Z or 0) * b)
    end
    return Vector3.new((a.X or 0) * (b.X or 0), (a.Y or 0) * (b.Y or 0), (a.Z or 0) * (b.Z or 0))
end

Vector3MT.__index = function(self, key)
    if key == "Magnitude" then
        local x = rawget(self, "X") or 0
        local y = rawget(self, "Y") or 0
        local z = rawget(self, "Z") or 0
        return math.sqrt(x * x + y * y + z * z)
    end
    if key == "Unit" then
        local x = rawget(self, "X") or 0
        local y = rawget(self, "Y") or 0
        local z = rawget(self, "Z") or 0
        local m = math.sqrt(x * x + y * y + z * z)
        if m == 0 then return Vector3.new(0, 0, 0) end
        return Vector3.new(x / m, y / m, z / m)
    end
    return Vector3MT[key]
end

Vector3 = {
    zero = setmetatable({ X = 0, Y = 0, Z = 0 }, Vector3MT),
    one = setmetatable({ X = 1, Y = 1, Z = 1 }, Vector3MT),
    new = function(x, y, z)
        return setmetatable(
            { X = toNumber(x, 0), Y = toNumber(y, 0), Z = toNumber(z, 0) },
            Vector3MT
        )
    end,
}

local Color3MT = {}

Color3MT.__type = "Color3"

function Color3MT.__tostring(self)
    return string.format(
        "%.3f, %.3f, %.3f",
        toNumber(rawget(self, "R"), 0),
        toNumber(rawget(self, "G"), 0),
        toNumber(rawget(self, "B"), 0)
    )
end

function Color3MT.__eq(a, b)
    return rawget(a, "R") == rawget(b, "R")
        and rawget(a, "G") == rawget(b, "G")
        and rawget(a, "B") == rawget(b, "B")
end

function Color3MT:Lerp(other, alpha)
    alpha = toNumber(alpha, 0)
    return Color3.new(
        (self.R or 0) + ((other.R or 0) - (self.R or 0)) * alpha,
        (self.G or 0) + ((other.G or 0) - (self.G or 0)) * alpha,
        (self.B or 0) + ((other.B or 0) - (self.B or 0)) * alpha
    )
end

Color3MT.__index = Color3MT

function Color3MT.ToHex(self)
    local r = math.floor(clamp01(self.R) * 255 + 0.5)
    local g = math.floor(clamp01(self.G) * 255 + 0.5)
    local b = math.floor(clamp01(self.B) * 255 + 0.5)
    return string.format("%02X%02X%02X", r, g, b)
end

Color3 = {
    new = function(r, g, b)
        return setmetatable(
            { R = clamp01(r), G = clamp01(g), B = clamp01(b) },
            Color3MT
        )
    end,
    fromRGB = function(r, g, b)
        return Color3.new(toNumber(r, 0) / 255, toNumber(g, 0) / 255, toNumber(b, 0) / 255)
    end,
    fromHex = function(hex)
        hex = tostring(hex or ""):gsub("#", "")
        local r = tonumber(hex:sub(1, 2), 16) or 0
        local g = tonumber(hex:sub(3, 4), 16) or 0
        local b = tonumber(hex:sub(5, 6), 16) or 0
        return Color3.fromRGB(r, g, b)
    end,
    fromHSV = function(h, s, v)
        h = clamp01(h) * 6
        s = clamp01(s)
        v = clamp01(v)
        local i = math.floor(h)
        local f = h - i
        local p = v * (1 - s)
        local q = v * (1 - s * f)
        local t = v * (1 - s * (1 - f))
        if i == 0 then return Color3.new(v, t, p) end
        if i == 1 then return Color3.new(q, v, p) end
        if i == 2 then return Color3.new(p, v, t) end
        if i == 3 then return Color3.new(p, q, v) end
        if i == 4 then return Color3.new(t, p, v) end
        return Color3.new(v, p, q)
    end,
}

local function toVector2(value, fallback)
    if type(value) == "table" then
        if getmetatable(value) == Vector2MT then return value end
        local x = value.X
        local y = value.Y
        if x == nil then x = value.x end
        if y == nil then y = value.y end
        if x == nil then x = value[1] end
        if y == nil then y = value[2] end
        if x ~= nil or y ~= nil then return Vector2.new(x, y) end
    end
    return fallback
end

local function toColor3(value, fallback)
    if type(value) == "table" then
        if getmetatable(value) == Color3MT then return value end
        local r = value.R
        local g = value.G
        local b = value.B
        if r == nil then r = value.r end
        if g == nil then g = value.g end
        if b == nil then b = value.b end
        if r == nil then r = value[1] end
        if g == nil then g = value[2] end
        if b == nil then b = value[3] end
        if r ~= nil or g ~= nil or b ~= nil then return Color3.new(r, g, b) end
    end
    return fallback
end

-- ---------------------------------------------------------------- instances
local proxyMT = {}

local function unwrap(value)
    local guard = 0
    while type(value) == "table" and guard < 16 do
        if getmetatable(value) ~= proxyMT then break end
        value = rawget(value, "_target")
        guard = guard + 1
    end
    return value
end

local function instanceEquals(a, b)
    local idA = a._id
    local idB = b._id
    if idA == nil or idB == nil then return false end
    return idA == idB
end

proxyMT.__type = "Instance"

proxyMT.__index = function(self, key)
    local target = rawget(self, "_target")
    if target == nil then return nil end
    return target[key]
end

proxyMT.__newindex = function(self, key, value)
    local target = rawget(self, "_target")
    if target ~= nil then target[key] = value end
end

proxyMT.__tostring = function(self)
    local target = rawget(self, "_target")
    if target == nil then return "nil" end
    return tostring(target)
end

proxyMT.__eq = instanceEquals

local proxies = setmetatable({}, { __mode = "k" })

local trackedSet = setmetatable({}, { __mode = "k" })
local trackedList = {}

local function trackInstance(instance)
    if type(instance) ~= "table" then return instance end
    if not trackedSet[instance] then
        trackedSet[instance] = true
        trackedList[#trackedList + 1] = instance
    end
    return instance
end

if type(Instance) == "table" and type(Instance.new) == "function" then
    local rawNew = Instance.new
    Instance.new = function(class, parent)
        local instance = rawNew(class, parent)
        return trackInstance(instance)
    end
end

local function collectChildren(instance, out, seen)
    if type(instance) ~= "table" then return out end
    if seen[instance] then return out end
    seen[instance] = true
    local children = rawget(instance, "_children")
    if type(children) == "table" then
        for index = 1, #children do
            local child = children[index]
            out[#out + 1] = child
            collectChildren(child, out, seen)
        end
    end
    return out
end

local function gameRoot()
    return rawget(G, "game")
end

function getinstances()
    local out = {}
    local seen = {}
    local root = gameRoot()
    if type(root) == "table" then
        seen[root] = true
        out[1] = root
        collectChildren(root, out, seen)
    end
    for index = 1, #trackedList do
        local instance = trackedList[index]
        if not seen[instance] then
            seen[instance] = true
            out[#out + 1] = instance
        end
    end
    return out
end

function getnilinstances()
    local out = {}
    local seen = {}
    for index = 1, #trackedList do
        local instance = trackedList[index]
        if not seen[instance] and rawget(instance, "Parent") == nil then
            seen[instance] = true
            out[#out + 1] = instance
        end
    end
    return out
end

function getinstancesbyclass(class)
    local out = {}
    if type(class) ~= "string" then return out end
    local instances = getinstances()
    for index = 1, #instances do
        local instance = instances[index]
        if rawget(instance, "ClassName") == class then
            out[#out + 1] = instance
        end
    end
    return out
end

function getloadedmodules()
    local out = {}
    local instances = getinstances()
    for index = 1, #instances do
        local instance = instances[index]
        if rawget(instance, "ClassName") == "ModuleScript" then
            out[#out + 1] = instance
        end
    end
    return out
end

function getchildren(instance)
    instance = unwrap(instance)
    if type(instance) ~= "table" then return {} end
    local children = rawget(instance, "_children")
    if type(children) == "table" then
        local out = {}
        for index = 1, #children do out[index] = children[index] end
        return out
    end
    local method = instance.GetChildren
    if type(method) == "function" then
        local ok, result = pcall(method, instance)
        if ok and type(result) == "table" then return result end
    end
    return {}
end

function getdescendants(instance)
    instance = unwrap(instance)
    if type(instance) ~= "table" then return {} end
    local children = rawget(instance, "_children")
    if type(children) == "table" then
        local out = {}
        collectChildren(instance, out, {})
        return out
    end
    local method = instance.GetDescendants
    if type(method) == "function" then
        local ok, result = pcall(method, instance)
        if ok and type(result) == "table" then return result end
    end
    return {}
end

function getproperties(instance)
    instance = unwrap(instance)
    if type(instance) ~= "table" then return {} end
    local out = {}
    local props = rawget(instance, "_props")
    if type(props) == "table" then
        for key, value in pairs(props) do out[key] = value end
    end
    local direct = { "Name", "ClassName", "Parent" }
    for index = 1, #direct do
        local key = direct[index]
        local value = rawget(instance, key)
        if value ~= nil then out[key] = value end
    end
    return out
end

local RENDER_DEFAULTS = {
    Visible = false,
    Transparency = 0,
    Thickness = 1,
    Filled = false,
    ZIndex = 1,
    Text = "",
    Image = "",
    Font = 0,
    Rotation = 0,
    Center = false,
    Outline = false,
    Shape = 0,
}

function getrenderproperty(instance, property)
    if property == nil then return nil end
    local target = unwrap(instance)
    local kind = type(target)
    if kind == "table" or kind == "userdata" then
        local ok, value = pcall(function() return target[property] end)
        if ok and value ~= nil then return value end
    end
    local fallback = RENDER_DEFAULTS[property]
    if fallback ~= nil then return fallback end
    if property == "Color" then return Color3.new(1, 1, 1) end
    if property == "Position" or property == "Size" then return Vector2.new(0, 0) end
    return false
end

function gethiddenproperty(instance, property)
    if instance == nil or property == nil then return nil end
    local target = unwrap(instance)
    if type(target) ~= "table" and type(target) ~= "userdata" then return nil end
    local props = rawget(target, "_props")
    if type(props) == "table" then
        local value = props[property]
        if value ~= nil then return value end
    end
    local ok, value = pcall(function() return target[property] end)
    if ok then return value end
    return nil
end

function sethiddenproperty(instance, property, value)
    if instance == nil or property == nil then return false end
    local target = unwrap(instance)
    if type(target) ~= "table" and type(target) ~= "userdata" then return false end
    local ok = pcall(function() target[property] = value end)
    return ok
end

function getroot()
    return gameRoot()
end

local hiddenUi = nil

function gethui()
    if hiddenUi ~= nil then return hiddenUi end
    if type(Instance) == "table" and type(Instance.new) == "function" then
        local ok, folder = pcall(Instance.new, "Folder")
        if ok and type(folder) == "table" then
            folder.Name = "Lunar"
            trackInstance(folder)
            hiddenUi = folder
            return hiddenUi
        end
    end
    return gameRoot()
end

function cloneref(value)
    if type(value) ~= "table" and type(value) ~= "userdata" then return value end
    if getmetatable(value) == proxyMT then return value end
    local existing = proxies[value]
    if existing ~= nil then return existing end
    local proxy = setmetatable({ _target = value }, proxyMT)
    proxies[value] = proxy
    return proxy
end

function compareinstances(a, b)
    a = unwrap(a)
    b = unwrap(b)
    if a == nil or b == nil then return a == b end
    return a == b
end

function isnetworkowner(part)
    if part == nil then return false end
    return false
end

-- ------------------------------------------------------------------ signals
local SignalMT = {}
SignalMT.__index = SignalMT

local function newSignal(name)
    return setmetatable({ Name = tostring(name or "Signal"), _connections = {} }, SignalMT)
end

function SignalMT:Connect(callback)
    if type(callback) ~= "function" then
        error("Attempt to connect a non-function to a signal", 2)
    end
    local record = { Function = callback, Enabled = true }
    record.Disconnect = function() record.Enabled = false end
    self._connections[#self._connections + 1] = record
    return record
end

function SignalMT:Once(callback)
    local record = nil
    record = self:Connect(function(...)
        if record ~= nil then record.Enabled = false end
        callback(...)
    end)
    return record
end

function SignalMT:Fire(...)
    local connections = self._connections
    for index = 1, #connections do
        local record = connections[index]
        if record.Enabled ~= false and type(record.Function) == "function" then
            pcall(record.Function, ...)
        end
    end
end

function SignalMT:Wait()
    return nil
end

function SignalMT:DisconnectAll()
    local connections = self._connections
    for index = 1, #connections do connections[index].Enabled = false end
    self._connections = {}
end

function SignalMT:GetConnections()
    return getconnections(self)
end

SignalMT.__type = "RBXScriptSignal"

local InstanceMT = nil
local gameInstance = gameRoot()
if type(gameInstance) == "table" then InstanceMT = getmetatable(gameInstance) end

if type(InstanceMT) == "table" then
    InstanceMT.__type = "Instance"
    InstanceMT.__eq = instanceEquals

    InstanceMT.GetPropertyChangedSignal = function(self, property)
        self = unwrap(self)
        local key = tostring(property)
        local signals = rawget(self, "_signals")
        if type(signals) ~= "table" then
            signals = {}
            rawset(self, "_signals", signals)
        end
        if signals[key] == nil then signals[key] = newSignal(key) end
        return signals[key]
    end

    InstanceMT.GetAttributeChangedSignal = function(self, attribute)
        self = unwrap(self)
        local key = "Attribute:" .. tostring(attribute)
        local signals = rawget(self, "_signals")
        if type(signals) ~= "table" then
            signals = {}
            rawset(self, "_signals", signals)
        end
        if signals[key] == nil then signals[key] = newSignal(key) end
        return signals[key]
    end

    InstanceMT.GetChildren = function(self)
        self = unwrap(self)
        local children = rawget(self, "_children")
        local out = {}
        if type(children) == "table" then
            for index = 1, #children do out[index] = children[index] end
        end
        return out
    end
end

local ConnectionMT = {}

ConnectionMT.__index = function(self, key)
    local record = rawget(self, "_raw")
    if key == "Enabled" then
        if type(record) == "table" then return record.Enabled ~= false end
        return true
    end
    if key == "State" then
        if type(record) == "table" and record.Enabled == false then return "Disconnected" end
        return "Connected"
    end
    if key == "Function" then
        if type(record) == "table" then return record.Function end
        return nil
    end
    if key == "Thread" then
        if type(record) == "table" then return record.Thread end
        return nil
    end
    return rawget(ConnectionMT, key)
end

ConnectionMT.__type = "Connection"

function ConnectionMT:Fire(...)
    if self.Enabled == false then return end
    local callback = self.Function
    if type(callback) == "function" then return callback(...) end
end

function ConnectionMT:Defer(...)
    return self:Fire(...)
end

function ConnectionMT:Disable()
    local record = rawget(self, "_raw")
    if type(record) == "table" then record.Enabled = false end
    return true
end

function ConnectionMT:Enable()
    local record = rawget(self, "_raw")
    if type(record) == "table" then record.Enabled = true end
    return true
end

function ConnectionMT:Reconnect()
    return self:Enable()
end

function ConnectionMT:Disconnect()
    local record = rawget(self, "_raw")
    if type(record) ~= "table" then return end
    record.Enabled = false
    if type(record.Disconnect) == "function" then pcall(record.Disconnect) end
end

function ConnectionMT:__tostring()
    return "Connection(" .. tostring(self.State) .. ")"
end

function getconnections(signal)
    local out = {}
    if signal == nil then return out end
    local target = unwrap(signal)
    if type(target) ~= "table" and type(target) ~= "userdata" then return out end
    local connections = rawget(target, "_connections")
    if connections == nil then connections = rawget(target, "_conns") end
    if type(connections) ~= "table" then return out end
    for index = 1, #connections do
        local record = connections[index]
        if type(record) == "function" then
            record = { Function = record, Enabled = true }
        end
        if type(record) == "table" then
            out[#out + 1] = setmetatable({
                _raw = record,
                ForeignState = false,
            }, ConnectionMT)
        end
    end
    return out
end

-- ------------------------------------------------------------------ drawing
local drawObjects = {}
local drawSet = setmetatable({}, { __mode = "k" })

local DRAW_FONTS = {
    UI = 0,
    System = 1,
    Plex = 2,
    Monospace = 3,
}

local DRAW_DEFAULTS = {
    Visible = false,
    ZIndex = 1,
    Transparency = 0,
    Thickness = 1,
    Filled = false,
    Font = 0,
    Text = "",
    Image = "",
    Center = false,
    Outline = false,
    Rotation = 0,
    Shape = 0,
}

local DRAW_FACTORIES = {
    Color = function() return Color3.new(1, 1, 1) end,
    OutlineColor = function() return Color3.new(0, 0, 0) end,
    Position = function() return Vector2.new(0, 0) end,
    Size = function() return Vector2.new(0, 0) end,
}

local DrawMT = {}

local destroyDrawing

DrawMT.__type = "Drawing"

DrawMT.__index = function(self, key)
    local method = rawget(DrawMT, key)
    if method ~= nil then return method end
    local props = rawget(self, "_props")
    if type(props) == "table" then
        local value = props[key]
        if value ~= nil then return value end
    end
    local factory = DRAW_FACTORIES[key]
    if factory ~= nil then return factory() end
    return DRAW_DEFAULTS[key]
end

DrawMT.__newindex = function(self, key, value)
    local props = rawget(self, "_props")
    if type(props) ~= "table" then
        props = {}
        rawset(self, "_props", props)
    end
    if key == "Position" or key == "Size" then
        if type(value) == "number" then
            props[key] = value
            return
        end
        local vector = toVector2(value, nil)
        if vector ~= nil then props[key] = vector end
        return
    end
    if key == "Color" or key == "OutlineColor" then
        local color = toColor3(value, nil)
        if color ~= nil then props[key] = color end
        return
    end
    if key == "Transparency" then
        props[key] = clamp01(value)
        return
    end
    if key == "Thickness" or key == "ZIndex" or key == "Rotation" or key == "Shape" then
        props[key] = toNumber(value, 0)
        return
    end
    if key == "Visible" or key == "Filled" or key == "Center" or key == "Outline" then
        props[key] = value and true or false
        return
    end
    props[key] = value
end

function DrawMT:Remove()
    return destroyDrawing(self)
end

function DrawMT:Destroy()
    return destroyDrawing(self)
end

function DrawMT:Set(key, value)
    self[key] = value
end

function DrawMT:Get(key)
    return self[key]
end

function DrawMT.__tostring(self)
    return "Drawing(" .. tostring(self.Type) .. ")"
end

function destroyDrawing(drawing)
    if type(drawing) ~= "table" then return false end
    if not drawSet[drawing] then return false end
    drawSet[drawing] = nil
    for index = #drawObjects, 1, -1 do
        if drawObjects[index] == drawing then table.remove(drawObjects, index) end
    end
    rawset(drawing, "_removed", true)
    return true
end

local function newDrawing(kind)
    local drawing = {
        _props = { Type = tostring(kind or "Line") },
        _removed = false,
    }
    setmetatable(drawing, DrawMT)
    drawObjects[#drawObjects + 1] = drawing
    drawSet[drawing] = true
    return drawing
end

local function clearDrawings()
    for index = #drawObjects, 1, -1 do
        local drawing = drawObjects[index]
        drawSet[drawing] = nil
        rawset(drawing, "_removed", true)
        drawObjects[index] = nil
    end
    return true
end

local function getDrawingObjects()
    local out = {}
    for index = 1, #drawObjects do out[index] = drawObjects[index] end
    return out
end

local DrawingImpl = {}

function DrawingImpl.new(kind)
    return newDrawing(kind)
end

function DrawingImpl.clear()
    return clearDrawings()
end

function DrawingImpl.getobjects()
    return getDrawingObjects()
end

function DrawingImpl.isrenderobj(object)
    return type(object) == "table" and getmetatable(object) == DrawMT
end

DrawingImpl.Fonts = DRAW_FONTS

Drawing = setmetatable(DrawingImpl, {
    __call = function(_, kind) return newDrawing(kind) end,
})

function isrenderobj(object)
    return type(object) == "table" and getmetatable(object) == DrawMT
end

function getrenderobjects()
    return getDrawingObjects()
end

function clear()
    return clearDrawings()
end

function cleardrawcache()
    return clearDrawings()
end

-- ------------------------------------------------------------------ aliases
GAME = rawget(G, "GAME") or gameRoot()
WORKSPACE = rawget(G, "WORKSPACE") or rawget(G, "workspace")
