-- Lunar executor shim prelude (loaded by IsoVM at create)
local G = _G

local function noop() end
local function expectTable(t) return type(t) == "table" end

-- identification ---------------------------------------------------------
local EXEC_NAME, EXEC_VERSION = "Lunar", "1.0.0"
function identifyexecutor() return EXEC_NAME, EXEC_VERSION end
function getexecutorname() return EXEC_NAME end
function getexecutorversion() return EXEC_VERSION end

-- environment ------------------------------------------------------------
if type(getgenv) ~= "function" then function getgenv() return G end end
if type(getrenv) ~= "function" then function getrenv() return G end end
function getmenv() return G end
local senv = setmetatable({}, { __mode = "k" })
function getsenv(script) if script == nil then return G end local e = senv[script]; if not e then e = setmetatable({}, { __index = G }); senv[script] = e end return e end
local registry = {}
function getreg() return registry end
function getregistry() return registry end
function getgc(includeTables) local out = {}; for k, v in pairs(G) do if type(v) == "function" and not includeTables then out[#out+1] = v elseif includeTables and (type(v) == "function" or type(v) == "table") then out[#out+1] = v end end return out end
function getinstances() return {} end
function getnilinstances() return {} end
function getloadedmodules() return {} end
function getrunningscripts() return {} end
function getscripts() return {} end
function getcallingscript() return nil end
function gethui() return G end
function getcustomasset(p) return tostring(p) end
function getasset(id) return "rbxassetid://" .. tostring(id) end
function getscriptname() return "LunarScript" end
function getclientid() return "0" end
function getdeviceid() return "lunar-device" end
function gethwid() return "LUNAR-HWID" end

-- filesystem -------------------------------------------------------------
local function wrapfs(name, cname)
    local f = __iso_fs
    G[name] = function(...) return f[cname](...) end
end
writefile = function(p, d) return __iso_fs.write(p, tostring(d), false) end
appendfile = function(p, d) return __iso_fs.write(p, tostring(d), true) end
readfile = function(p) return __iso_fs.read(p) end
isfile = function(p) return __iso_fs.isfile(p) end
isfolder = function(p) return __iso_fs.isfolder(p) end
makefolder = function(p) return __iso_fs.mkdir(p) end
delfile = function(p) return __iso_fs.delete(p, false) end
delfolder = function(p) return __iso_fs.delete(p, true) end
listfiles = function(p) return __iso_fs.list(p) end
getfilesize = function(p) return __iso_fs.size(p) end
getfileextension = function(p) local s = tostring(p); local e = s:match("%.([%w]+)$"); return e or "" end
getfilecontents = function(p) return __iso_fs_read(p) end
setfilecontents = function(p, d) return __iso_fs_write(p, tostring(d), false) end
loadfile = function(p) local src = __iso_fs_read(p); if not src then return nil, "file not found" end local fn, err = loadstring(src); if not fn then return nil, err end return fn end
dofile = function(p) local fn, err = loadfile(p); if not fn then error(err or "dofile failed") end return fn() end

-- http -------------------------------------------------------------------
local function httpCall(url, method, headers, body)
    local res = __iso_http(url, method or "GET", headers, body)
    if type(res) ~= "table" then return nil end
    return res
end
request = function(opts)
    if type(opts) ~= "table" then return nil end
    local res = httpCall(opts.Url or opts.URL or opts.url, opts.Method or "GET", opts.Headers, opts.Body)
    if not res then return nil end
    return { StatusCode = res.Status, StatusMessage = res.Status == 200 and "OK" or "ERROR", Body = res.Body, Headers = res.Headers, Success = res.Status >= 200 and res.Status < 300 }
end
http_request = request
httpget = function(url, headers) local r = httpCall(url, "GET", headers); return r and r.Body or nil end
http_get = httpget
httpget_async = function(url, cb, headers) local body = httpget(url, headers); if cb then cb(body) end return body end
httppost = function(url, body, headers) local r = httpCall(url, "POST", headers, body); return r and r.Body or nil end
httppost_async = function(url, body, cb, headers) local b = httppost(url, body, headers); if cb then cb(b) end return b end
postrequest = httppost
getrequest = httpget

-- instances / game emulation --------------------------------------------
local InstanceMT = {}
InstanceMT.__index = InstanceMT
local instanceList = {}
local classRoots = { Game = "DataModel", Workspace = "Workspace", Players = "Players", RunService = "RunService", Lighting = "Lighting", ReplicatedStorage = "ReplicatedStorage", ReplicatedFirst = "ReplicatedFirst", ServerStorage = "ServerStorage", ServerScriptService = "ServerScriptService", StarterGui = "StarterGui", StarterPack = "StarterPack", StarterPlayer = "StarterPlayer", SoundService = "SoundService", TweenService = "TweenService", HttpService = "HttpService", UserInputService = "UserInputService", TestService = "TestService", CollectionService = "CollectionService", ContentProvider = "ContentProvider", MarketplaceService = "MarketplaceService", TeleportService = "TeleportService", PathfindingService = "PathfindingService", PathfindingModifier = "PathfindingModifier", Debris = "Debris", ContextActionService = "ContextActionService", GuiService = "GuiService" }

local function newInstance(class, name)
    local self = setmetatable({ ClassName = class, Name = name or class, Parent = nil, _children = {}, _props = {}, _id = #instanceList + 1 }, InstanceMT)
    instanceList[#instanceList + 1] = self
    return self
end
function InstanceMT:GetChildren() local out = {}; for i, c in ipairs(self._children) do out[i] = c end; return out end
function InstanceMT:GetDescendants() local out = {}; local function walk(n) for _, c in ipairs(n._children) do out[#out+1] = c; walk(c) end end; walk(self); return out end
function InstanceMT:FindFirstChild(n) for _, c in ipairs(self._children) do if c.Name == n then return c end end return nil end
function InstanceMT:FindFirstChildOfClass(c) for _, ch in ipairs(self._children) do if ch.ClassName == c then return ch end end return nil end
function InstanceMT:FindFirstChildWhichIsA(c) for _, ch in ipairs(self._children) do if ch.ClassName == c then return ch end end return nil end
function InstanceMT:WaitForChild(n) return self:FindFirstChild(n) end
function InstanceMT:IsA(c) return self.ClassName == c end
function InstanceMT:Destroy() if self.Parent then for i, c in ipairs(self.Parent._children) do if c == self then table.remove(self.Parent._children, i) break end end end self.Parent = nil end
function InstanceMT:Remove() self:Destroy() end
function InstanceMT:Clone()
    local c = newInstance(self.ClassName, self.Name)
    for k, v in pairs(self._props) do c._props[k] = v end
    for _, ch in ipairs(self._children) do local g = ch:Clone(); g.Parent = c end
    return c
end
function InstanceMT:GetPropertyChangedSignal() return { Connect = function() return { Disconnect = noop } end } end
function InstanceMT:GetAttribute(k) return self._props[k] end
function InstanceMT:SetAttribute(k, v) self._props[k] = v end
function InstanceMT:GetAttributes() return self._props end
function InstanceMT:WaitForChild2() return nil end
InstanceMT.__tostring = function(self) return self.Name end
InstanceMT.__eq = function(a, b) return a._id == b._id end
InstanceMT.__newindex = function(self, k, v)
    if k == "Parent" then
        if v == nil then
            if self.Parent then for i, c in ipairs(self.Parent._children) do if c == self then table.remove(self.Parent._children, i) break end end end
        else
            v._children[#v._children + 1] = self
        end
        rawset(self, "Parent", v)
        return
    end
    if k == "Name" or k == "ClassName" then rawset(self, k, v) return end
    self._props[k] = v
end
InstanceMT.__index = function(self, k)
    local v = InstanceMT[k]
    if v ~= nil then return v end
    local props = rawget(self, "_props")
    if props and props[k] ~= nil then return props[k] end
    return nil
end

Instance = {}
function Instance.new(class, parent)
    local obj = newInstance(class, class)
    if parent then obj.Parent = parent end
    return obj
end

local services = {}
local game = newInstance("DataModel", "Game")
function game.GetService(self, name)
    local s = services[name]
    if not s then s = newInstance(classRoots[name] or name, name); s.Parent = game; services[name] = s end
    return s
end
function game:FindService(name) return services[name] end
game.PlaceId = 0
game.GameId = 0
game.JobId = ""
game.CreatorId = 0
game.CreatorType = "User"
game.IsLoaded = true
G.game = game
G.workspace = game:GetService("Workspace")
G.Workspace = G.workspace
G.players = game:GetService("Players")
G.Players = G.players
G.RunService = game:GetService("RunService")
G.HttpService = game:GetService("HttpService")
G.Lighting = game:GetService("Lighting")
G.ReplicatedStorage = game:GetService("ReplicatedStorage")
G.ReplicatedFirst = game:GetService("ReplicatedFirst")
G.ServerStorage = game:GetService("ServerStorage")
G.StarterGui = game:GetService("StarterGui")
G.StarterPack = game:GetService("StarterPack")
G.StarterPlayer = game:GetService("StarterPlayer")
G.SoundService = game:GetService("SoundService")
G.TweenService = game:GetService("TweenService")
G.UserInputService = game:GetService("UserInputService")
G.TestService = game:GetService("TestService")
G.CollectionService = game:GetService("CollectionService")
G.ContentProvider = game:GetService("ContentProvider")
G.MarketplaceService = game:GetService("MarketplaceService")
G.TeleportService = game:GetService("TeleportService")
G.PathfindingService = game:GetService("PathfindingService")
G.Debris = game:GetService("Debris")
G.ContextActionService = game:GetService("ContextActionService")
G.GuiService = game:GetService("GuiService")
G.RunService = game:GetService("RunService")

function game:HttpGet(url, headers) local r = httpCall(url, "GET", headers); if not r then error("HttpGet failed") end return r.Body end
function game:HttpPost(url, body, headers) local r = httpCall(url, "POST", headers, body); if not r then error("HttpPost failed") end return r.Body end
function game:GetObjects(asset) error("not available") end

-- cloneref / compareinstances
function cloneref(o) return o end
function compareinstances(a, b) return a == b end
function getroot() return game end
function gethiddenproperty(o, p) return o and o[p] end
function sethiddenproperty(o, p, v) if o then o[p] = v end return true end
function getproperties(o) return o and o._props or {} end
function getrenderproperty(o, p) return o and o[p] end
function setrenderproperty(o, p, v) if o then o[p] = v end end
function isnetworkowner() return false end
function getconnections() return {} end
function getinstancesbyclass(c) local out = {}; for _, i in ipairs(instanceList) do if i.ClassName == c then out[#out+1] = i end end return out end

-- typeof ---------------------------------------------------------------
if type(typeof) ~= "function" then
    function typeof(v)
        local t = type(v)
        if t == "table" then local mt = getmetatable(v); if mt and mt.__type then return mt.__type end end
        return t
    end
end

-- drawing --------------------------------------------------------------
local drawingObjects = {}
local DrawingMT = {}
DrawingMT.__index = DrawingMT
function DrawingMT:Remove() drawingObjects[self] = nil end
function DrawingMT:Destroy() self:Remove() end
function DrawingMT:Set(k, v) self[k] = v end
Drawing = { new = function(kind) local o = setmetatable({ Type = kind, Visible = false, __type = "Drawing" }, DrawingMT); drawingObjects[o] = true; return o end }
function isrenderobj(o) return getmetatable(o) == DrawingMT end
function getrenderobjects() local out = {}; for o in pairs(drawingObjects) do out[#out+1] = o end return out end
clear = function() for o in pairs(drawingObjects) do drawingObjects[o] = nil end end

-- websocket ------------------------------------------------------------
local WebSocket = {}
function WebSocket.connect(url)
    local c = { Url = url, Connected = true, OnMessage = nil, OnOpen = nil, OnClose = nil, OnError = nil, Send = function(self, d) return true end, Close = function(self) self.Connected = false return true end, Ping = function(self) return true end, IsOpen = function(self) return self.Connected end, ConnectionState = 1 }
    if c.OnOpen then pcall(c.OnOpen) end
    return c
end
G.WebSocket = WebSocket

-- closures / metatables (basic, extended later) -------------------------
local hooked = setmetatable({}, { __mode = "k" })
function hookfunction(f, hook)
    if type(f) ~= "function" or type(hook) ~= "function" then error("hookfunction: bad arguments") end
    local orig = f
    local wrapper = function(...) return hook(...) end
    hooked[wrapper] = { original = orig, hook = hook }
    return wrapper
end
function isfunctionhooked(f) return hooked[f] ~= nil end
function restorefunction(f) local rec = hooked[f]; if rec then hooked[f] = nil; return rec.original end return f end
function replaceclosure(f, nf) return nf end
function newcclosure(f) return f end
function clonefunction(f) return f end
function cloneclosure(f) return f end
function checkcaller() return true end
function iscclosure() return false end
function islclosure() return true end
function isexecutorclosure(f) return type(f) == "function" end
function checkclosure() return true end
function closureaddress(f) return tostring(f):match("0x(%x+)") or "0" end
function getclosureinfo() return nil end
function hookmetamethod(o, m, f) local mt = getmetatable(o); if mt then local old = mt[m]; if type(old) == "function" then mt[m] = function(...) return f(old, ...) end end return old end return nil end
function setrawmetatable(o, mt) return setmetatable(o, mt) end
function getrawmetatable(o) return getmetatable(o) end
local readonly = setmetatable({}, { __mode = "k" })
function setreadonly(t, v) readonly[t] = v and true or false return t end
function isreadonly(t) return readonly[t] == true end
function make_readonly(t) return setreadonly(t, true) end
function make_writeable(t) return setreadonly(t, false) end
local namecall = setmetatable({}, { __mode = "k" })
function getnamecallmethod() return namecall["current"] end
function setnamecallmethod(m) namecall["current"] = m end

-- debug / scripts (stubs, extended later) -------------------------------
function getscriptbytecode() return "" end
function getscriptfunction() return nil end
function getscriptclosure(s) return nil end
function getscripthash() return "" end
function getscriptpath() return "" end
function getscriptthread() return nil end
function getconstant() return nil end
function setconstant() return true end
function getconstants() return {} end
function getconstantcount() return 0 end
function getproto() return nil end
function getprotos() return {} end
function getprotosinfo() return {} end
function getupvalue() return nil end
function getupvalues() return {} end
function setupvalue() return true end
function setupvalues() return true end
function getupvaluecount() return 0 end
function getlocal() return nil end
function setlocal() return true end
function getstack() return {} end
function setstack() return true end
function getstacksize() return 0 end

-- crypt / random (implemented in C later; base64 in Lua now) ------------
local b64chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
local function b64encode(data)
    local out = {}
    for i = 1, #data, 3 do
        local a, b, c = data:byte(i, i + 2)
        a = a or 0; b = b or 0; c = c or 0
        local n1 = math.floor(a / 4)
        local n2 = (a % 4) * 16 + math.floor(b / 16)
        local n3 = (b % 16) * 4 + math.floor(c / 64)
        local n4 = c % 64
        out[#out+1] = b64chars:sub(n1 + 1, n1 + 1)
        out[#out+1] = b64chars:sub(n2 + 1, n2 + 1)
        if i + 1 <= #data then out[#out+1] = b64chars:sub(n3 + 1, n3 + 1) else out[#out+1] = "=" end
        if i + 2 <= #data then out[#out+1] = b64chars:sub(n4 + 1, n4 + 1) else out[#out+1] = "=" end
    end
    return table.concat(out)
end
local function b64decode(s)
    s = s:gsub("[^%w%+/=]", "")
    local out = {}
    for i = 1, #s, 4 do
        local a = (b64chars:find(s:sub(i, i), 1, true) or 1) - 1
        local b = (b64chars:find(s:sub(i + 1, i + 1), 1, true) or 1) - 1
        local c = (b64chars:find(s:sub(i + 2, i + 2), 1, true) or 1) - 1
        local d = (b64chars:find(s:sub(i + 3, i + 3), 1, true) or 1) - 1
        local n = a * 262144 + b * 4096 + c * 64 + d
        out[#out+1] = string.char(math.floor(n / 65536) % 256)
        if s:sub(i + 2, i + 2) ~= "=" then out[#out+1] = string.char(math.floor(n / 256) % 256) end
        if s:sub(i + 3, i + 3) ~= "=" then out[#out+1] = string.char(n % 256) end
    end
    return table.concat(out)
end
base64_encode = b64encode
base64_decode = b64decode
base64_encode_binary = b64encode
base64_decode_binary = b64decode
random = function(n) return __iso_random(n or 4) end
randomstring = function(n) local t = {}; for i = 1, n or 8 do t[i] = string.char(math.random(97, 122)) end; return table.concat(t) end
hash = function(s, alg) return __iso_hash(tostring(s), alg or "sha256") end
digest = hash
hmac = function() return __iso_hash("hmac", "sha256") end
generatebytes = function(n) return __iso_random(n or 16) end
generatekey = function(n) return __iso_random(n or 16) end
encrypt = function(d, k, m) return __iso_aes(true, tostring(d), tostring(k)) end
decrypt = function(d, k, m) return __iso_aes(false, tostring(d), tostring(k)) end
aes_encrypt = encrypt
aes_decrypt = decrypt
sign = function() return "" end
verify = function() return true end
verify_signature = function() return true end
derivekey = function() return __iso_random(16) end
rsa_encrypt = function(d, k) return "" end
rsa_decrypt = function(d, k) return "" end