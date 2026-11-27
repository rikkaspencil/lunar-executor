-- =====================================================================
-- Lunar executor emulation: environment and identification layer
-- Loaded by IsoVM after prelude.lua, in filename order.
--
-- Owns: getexecutorname, getexecutorversion, identifyexecutor,
--       getfenv, setfenv, getgc, getgenv, getgenv_isolation,
--       getgenv_persistence, gethui, getmenv, getreg, getrenv,
--       getrenv_environment, getrenv_global, getsenv,
--       getclientid, getdeviceid, gethwid, getscriptname
-- =====================================================================

local G = _G
local rawType = type

local EXECUTOR_NAME = "Lunar"
local EXECUTOR_VERSION = "1.0.0"

local debugLib = G.debug

-- ---------------------------------------------------------------------
-- identification helpers
-- ---------------------------------------------------------------------

-- Cheap deterministic FNV style digest, only used when the shim hash
-- helper is not available.
local function fallbackDigest(seed)
    local h1, h2 = 2166136261, 3735928559
    for index = 1, #seed do
        local byte = string.byte(seed, index)
        h1 = (h1 * 1000003 + byte) % 4294967296
        h2 = (h2 * 999983 + byte * 131) % 4294967296
    end
    return string.format(
        "%08x%08x%08x%08x",
        h1,
        h2,
        (h1 + h2) % 4294967296,
        (h1 * 31 + h2 * 17) % 4294967296
    )
end

local function digestOf(seed)
    if rawType(__iso_hash) == "function" then
        local ok, digest = pcall(__iso_hash, seed, "sha256")
        if ok and rawType(digest) == "string" and #digest >= 32 then
            return digest
        end
    end
    return fallbackDigest(seed)
end

-- The seed stays identical between executions of the same installation,
-- so device and hardware identifiers are stable, not per-process random.
local function installationSeed()
    local parts = { "lunar", EXECUTOR_VERSION }
    if rawType(__iso_root) == "function" then
        local ok, root = pcall(__iso_root)
        if ok and rawType(root) == "string" then
            parts[#parts + 1] = root
        end
    end
    return table.concat(parts, "|")
end

local idCache = {}

local function stableId(kind, salt, length, uppercase)
    local cached = idCache[kind]
    if cached ~= nil then
        return cached
    end
    local digest = digestOf(installationSeed() .. "|" .. salt)
    local value = string.sub(digest, 1, length or 32)
    if uppercase then
        value = string.upper(value)
    else
        value = string.lower(value)
    end
    idCache[kind] = value
    return value
end

function G.getexecutorname()
    return EXECUTOR_NAME
end

function G.getexecutorversion()
    return EXECUTOR_VERSION
end

-- identifyexecutor()          -> name, version
-- identifyexecutor(true)      -> name only
function G.identifyexecutor(nameOnly)
    if nameOnly == true then
        return EXECUTOR_NAME
    end
    return EXECUTOR_NAME, EXECUTOR_VERSION
end

function G.getclientid()
    return stableId("client", "client-id", 32, false)
end

function G.getdeviceid()
    return stableId("device", "device-id", 32, false)
end

function G.gethwid()
    return stableId("hwid", "hardware-id", 32, true)
end

-- ---------------------------------------------------------------------
-- script name
-- ---------------------------------------------------------------------

-- Chunk names that belong to the host or to the executor itself never
-- describe the calling script, so they are not reported as a script name.
local HOST_CHUNK_NAMES = {
    iso = true,
    ["[C]"] = true,
    ["=[C]"] = true,
    std = true,
    boot = true
}

local function basename(source)
    source = source:gsub("^@", "")
    local tail = source:match("([^/\\]+)$") or source
    return (tail:gsub("%.luau?$", ""))
end

local function isScriptSource(source)
    if rawType(source) ~= "string" or source == "" then
        return false
    end
    local bare = source:gsub("^@", "")
    if HOST_CHUNK_NAMES[bare] or HOST_CHUNK_NAMES[source] then
        return false
    end
    local lower = string.lower(bare)
    if lower:find("prelude", 1, true) then
        return false
    end
    if bare:find("/", 1, true) or bare:find("\\", 1, true) then
        return true
    end
    return lower:find("%.lua") ~= nil
end

local function stackScriptName()
    if rawType(debugLib) ~= "table" or rawType(debugLib.info) ~= "function" then
        return nil
    end
    for level = 2, 8 do
        local ok, infoSource = pcall(debugLib.info, level, "s")
        if not ok or infoSource == nil then
            return nil
        end
        if isScriptSource(infoSource) then
            local name = basename(infoSource)
            if name ~= "" then
                return name
            end
        end
    end
    return nil
end

function G.getscriptname(target)
    if rawType(target) == "string" and target ~= "" then
        return basename(target)
    end
    if rawType(target) == "table" and rawType(target.Name) == "string" then
        return target.Name
    end
    return stackScriptName() or "LunarScript"
end

-- ---------------------------------------------------------------------
-- environments
-- ---------------------------------------------------------------------

local genv = G
local renv = G

function G.getgenv()
    return genv
end

local genvIsolated = false
local genvPersistent = true

-- getgenv_isolation() returns true when every script gets a private
-- global table. Lunar shares one table, so this reports false.
-- Passing a boolean flips the reported mode.
function G.getgenv_isolation(state)
    if rawType(state) == "boolean" then
        genvIsolated = state
    end
    return genvIsolated
end

-- getgenv_persistence() returns true when the shared global table
-- survives script termination and the next execution can read it.
function G.getgenv_persistence(state)
    if rawType(state) == "boolean" then
        genvPersistent = state
    end
    return genvPersistent
end

function G.getrenv()
    return renv
end

function G.getrenv_environment()
    return renv
end

-- Lookup of a single Roblox side global, without handing out the whole
-- environment table. No argument returns the table itself.
function G.getrenv_global(name)
    if name == nil then
        return renv
    end
    if rawType(name) ~= "string" then
        return nil
    end
    local ok, value = pcall(function()
        return renv[name]
    end)
    if ok then
        return value
    end
    return nil
end

local senvByScript = setmetatable({}, { __mode = "k" })

local function newScriptEnvironment(script)
    local env = {}
    if rawType(script) == "table" then
        env.Name = script.Name
        env.Parent = script.Parent
        env.script = script
    end
    return setmetatable(env, { __index = G })
end

function G.getsenv(script)
    if script == nil then
        return G
    end
    local env = senvByScript[script]
    if env == nil then
        env = newScriptEnvironment(script)
        senvByScript[script] = env
    end
    return env
end

local menvByModule = setmetatable({}, { __mode = "k" })

function G.getmenv(module)
    if module == nil then
        return G
    end
    local env = menvByModule[module]
    if env == nil then
        env = newScriptEnvironment(module)
        menvByModule[module] = env
    end
    return env
end

-- ---------------------------------------------------------------------
-- registry and garbage collector surface
-- ---------------------------------------------------------------------

local registry
do
    local ok, existing = pcall(function()
        return G.getreg()
    end)
    if ok and rawType(existing) == "table" then
        registry = existing
    else
        registry = {}
    end
end

if rawType(registry._LOADED) ~= "table" then
    registry._LOADED = {}
end
if rawType(registry._PRELOAD) ~= "table" then
    registry._PRELOAD = {}
end

function G.getreg()
    return registry
end

function G.getregistry()
    return registry
end

local function collectGc(includeTables)
    local out = {}
    local seen = {}

    local function add(value)
        if seen[value] then
            return
        end
        seen[value] = true
        out[#out + 1] = value
    end

    for _, value in pairs(G) do
        local kind = rawType(value)
        if kind == "function" then
            add(value)
        elseif includeTables and kind == "table" then
            add(value)
        end
    end

    if includeTables and rawType(G.game) == "table" then
        local ok, descendants = pcall(function()
            return G.game:GetDescendants()
        end)
        if ok and rawType(descendants) == "table" then
            for _, instance in ipairs(descendants) do
                add(instance)
            end
        end
    end

    return out
end

function G.getgc(includeTables)
    return collectGc(includeTables == true)
end

-- ---------------------------------------------------------------------
-- hidden UI container
-- ---------------------------------------------------------------------

local hui

function G.gethui()
    if hui ~= nil then
        return hui
    end
    local built
    local ok = pcall(function()
        if rawType(G.Instance) ~= "table" or rawType(G.Instance.new) ~= "function" then
            return
        end
        local folder = G.Instance.new("Folder")
        folder.Name = "Lunar"
        local coreGui = nil
        if rawType(G.game) == "table" and rawType(G.game.GetService) == "function" then
            local gotCore, service = pcall(G.game.GetService, G.game, "CoreGui")
            if gotCore then
                coreGui = service
            end
        end
        if coreGui ~= nil then
            folder.Parent = coreGui
        end
        built = folder
    end)
    if not ok or built == nil then
        built = {}
    end
    hui = built
    return hui
end

-- ---------------------------------------------------------------------
-- getfenv / setfenv
-- ---------------------------------------------------------------------

local nativeGetfenv = rawType(getfenv) == "function" and getfenv or nil
local nativeSetfenv = rawType(setfenv) == "function" and setfenv or nil

if nativeGetfenv == nil then
    nativeGetfenv = function()
        return G
    end
end

if nativeSetfenv == nil then
    nativeSetfenv = function(target)
        return target
    end
end

-- Lua numbers a stack level from the caller of the API, the wrapper adds
-- one frame, level 0 still means the global thread environment.
local function callerLevel(target)
    if rawType(target) ~= "number" then
        return target
    end
    if target <= 0 then
        return target
    end
    return target + 1
end

local function debugGetfenv(target)
    if target == nil then
        return nativeGetfenv(2)
    end
    return nativeGetfenv(callerLevel(target))
end

local function debugSetfenv(target, env)
    if rawType(env) ~= "table" then
        error("setfenv: environment must be a table, got " .. rawType(env), 2)
    end
    if target == nil then
        return nativeSetfenv(2, env)
    end
    return nativeSetfenv(callerLevel(target), env)
end

if rawType(debugLib) == "table" then
    debugLib.getfenv = debugGetfenv
    debugLib.setfenv = debugSetfenv
    debugLib.getregistry = function()
        return G.getreg()
    end
end

-- Keep the global pair validated and total, they are part of the same
-- environment surface.
function G.getfenv(target)
    if target == nil then
        return nativeGetfenv(2)
    end
    return nativeGetfenv(callerLevel(target))
end

function G.setfenv(target, env)
    if rawType(env) ~= "table" then
        error("setfenv: environment must be a table, got " .. rawType(env), 2)
    end
    if target == nil then
        return nativeSetfenv(2, env)
    end
    return nativeSetfenv(callerLevel(target), env)
end
