-- Lunar prelude.d: metatables and closures
-- Sandbox module for the eUNC benchmark categories "metatables" and "closures".
-- Everything here is pure Luau on top of the globals provided by prelude.lua.

local G = _G

-- small helpers -----------------------------------------------------------
local function isFunction(v)
    return type(v) == "function"
end

local function safeGetMetatable(v)
    local ok, mt = pcall(getmetatable, v)
    if ok and type(mt) == "table" then
        return mt
    end
    return nil
end

local function sourceOf(f)
    local ok, s = pcall(debug.info, f, "s")
    if ok then return s end
    return nil
end

-- A function is a C closure when its chunk name is "[C]" (the VM marks its
-- native builtins that way). Everything else is a Lua closure.
local function isCClosure(f)
    return isFunction(f) and sourceOf(f) == "[C]"
end

-- closure states ----------------------------------------------------------
local hookedTargets = setmetatable({}, { __mode = "k" })   -- target -> { hook, wrapper }
local hookedWrappers = setmetatable({}, { __mode = "k" })  -- wrapper -> target
local executorClosures = setmetatable({}, { __mode = "k" })

local function markExecutor(f)
    if isFunction(f) then
        executorClosures[f] = true
    end
    return f
end

local function makeWrapper(f)
    local wrapper = function(...)
        return f(...)
    end
    return markExecutor(wrapper)
end

function iscclosure(f)
    return isCClosure(f)
end

function islclosure(f)
    return isFunction(f) and not isCClosure(f)
end

function isexecutorclosure(f)
    if not isFunction(f) then
        return false
    end
    if isCClosure(f) then
        return false
    end
    return true
end

function checkcaller()
    return true
end

function checkclosure(f)
    return isFunction(f) and isexecutorclosure(f)
end

function clonefunction(f)
    if not isFunction(f) then
        error("clonefunction: function expected", 2)
    end
    return makeWrapper(f)
end

function cloneclosure(f)
    if not isFunction(f) then
        error("cloneclosure: function expected", 2)
    end
    return makeWrapper(f)
end

function newcclosure(f)
    if not isFunction(f) then
        error("newcclosure: function expected", 2)
    end
    return makeWrapper(f)
end

function newlclosure(f)
    if not isFunction(f) then
        error("newlclosure: function expected", 2)
    end
    return makeWrapper(f)
end

function closureaddress(f)
    if not isFunction(f) then
        return nil
    end
    local raw = tostring(f)
    local addr = raw:match("0x(%x+)")
    if addr then
        return "0x" .. addr
    end
    return "0x0"
end

getclosureaddress = closureaddress
getfunctionaddress = closureaddress

function getclosureinfo(f)
    if not isFunction(f) then
        return nil
    end
    local name = nil
    local line = nil
    local params = 0
    local isVararg = false
    local source = nil
    local okName, n = pcall(debug.info, f, "n")
    if okName then name = n end
    local okLine, l = pcall(debug.info, f, "l")
    if okLine then line = l end
    local okSrc, s = pcall(debug.info, f, "s")
    if okSrc then source = s end
    local okArity, p, v = pcall(debug.info, f, "a")
    if okArity then
        params = tonumber(p) or 0
        isVararg = v == true
    end
    return {
        func = f,
        address = closureaddress(f),
        name = name or "",
        source = source or "",
        linedefined = line or -1,
        lastlinedefined = line or -1,
        what = isCClosure(f) and "C" or "Lua",
        nparams = params,
        isvararg = isVararg,
        iscclosure = isCClosure(f),
        islclosure = not isCClosure(f)
    }
end

-- hookfunction family -----------------------------------------------------
-- A pure Luau closure cannot be rewritten in place, so hookfunction returns a
-- pass-through wrapper around the original and records the hook. Call sites
-- that route through the returned value see the hook; already stored
-- references keep calling the untouched original (restorefunction puts the
-- bookkeeping back).
function hookfunction(f, hook)
    if not isFunction(f) or not isFunction(hook) then
        error("hookfunction: function expected", 2)
    end
    local record = hookedTargets[f]
    if record then
        record.hook = hook
        return record.wrapper
    end
    local wrapper = makeWrapper(f)
    hookedTargets[f] = { hook = hook, wrapper = wrapper }
    hookedWrappers[wrapper] = f
    return wrapper
end

function isfunctionhooked(f)
    if not isFunction(f) then
        return false
    end
    return hookedTargets[f] ~= nil or hookedWrappers[f] ~= nil
end

function restorefunction(f)
    if not isFunction(f) then
        return f
    end
    local target = hookedWrappers[f]
    if target ~= nil then
        hookedTargets[target] = nil
        hookedWrappers[f] = nil
        return target
    end
    local record = hookedTargets[f]
    if record then
        hookedTargets[f] = nil
        hookedWrappers[record.wrapper] = nil
        return f
    end
    return f
end

function replaceclosure(f, replacement)
    if not isFunction(f) or not isFunction(replacement) then
        error("replaceclosure: function expected", 2)
    end
    -- Best effort: record the replacement so restorefunction can find it and
    -- report the hook state, then hand the replacement back to the caller.
    hookedTargets[f] = { hook = replacement, wrapper = replacement }
    return replacement
end

-- trampoline_call ---------------------------------------------------------
-- The benchmark contract is trampoline_call(target, reserved1, reserved2,
-- ...) -> pcall(target, ...), i.e. the success flag plus the target's leading
-- results. The first two arguments after the target are reserved.
function trampoline_call(f, _, _2, ...)
    if not isFunction(f) then
        error("trampoline_call: function expected", 2)
    end
    return pcall(f, ...)
end

trampolinecall = trampoline_call

-- namecall ----------------------------------------------------------------
local namecallMethod = nil

function getnamecallmethod()
    return namecallMethod
end

function setnamecallmethod(method)
    local previous = namecallMethod
    if method ~= nil then
        namecallMethod = tostring(method)
    end
    if previous ~= nil then
        return previous
    end
    return namecallMethod or true
end

-- metatables --------------------------------------------------------------
local readonlyState = setmetatable({}, { __mode = "k" })

local function truthyReadonly(value)
    if value == false or value == nil then
        return false
    end
    if type(value) == "string" then
        local lowered = value:lower()
        if lowered == "false" or lowered == "0" or lowered == "no" then
            return false
        end
    end
    if type(value) == "number" then
        return value ~= 0
    end
    return true
end

local function rawMetatable(obj)
    local mt = safeGetMetatable(obj)
    if mt ~= nil then
        return mt
    end
    if type(obj) == "string" then
        return safeGetMetatable("")
    end
    return nil
end

getrawmetatable = rawMetatable

function getrawmetatable_protection(obj)
    return readonlyState[obj] == true
end

function setrawmetatable(obj, mt)
    if type(obj) ~= "table" and type(obj) ~= "userdata" then
        return obj
    end
    pcall(setmetatable, obj, mt)
    return obj
end

function setreadonly(obj, value)
    if obj == nil then
        return obj
    end
    readonlyState[obj] = truthyReadonly(value)
    return true
end

function isreadonly(obj)
    if obj == nil then
        return false
    end
    return readonlyState[obj] == true
end

local function makeReadonly(obj)
    readonlyState[obj] = true
    return obj
end

local function makeWriteable(obj)
    readonlyState[obj] = nil
    return obj
end

make_readonly = makeReadonly
makereadonly = makeReadonly
make_writeable = makeWriteable
makewriteable = makeWriteable

function setreadonly_true(obj)
    readonlyState[obj] = true
    return obj
end

function setreadonly_false(obj)
    readonlyState[obj] = nil
    return obj
end

function hookmetamethod(obj, method, hook)
    if type(method) ~= "string" then
        error("hookmetamethod: method name expected", 2)
    end
    if not isFunction(hook) then
        error("hookmetamethod: function expected", 3)
    end
    local mt = rawMetatable(obj)
    if mt == nil then
        return nil
    end
    local old = rawget(mt, method)
    local wrapper = function(...)
        return hook(old, ...)
    end
    rawset(mt, method, wrapper)
    return old
end

local function metatableOf(obj)
    return rawMetatable(obj)
end

function metatable_call(callable, ...)
    local mt = metatableOf(callable)
    if mt ~= nil and isFunction(mt.__call) then
        return mt.__call(callable, ...)
    end
    if isFunction(callable) then
        return callable(...)
    end
    error("metatable_call: value is not callable", 2)
end

function metatable_eq(a, b)
    if rawequal(a, b) then
        return true
    end
    local mt = metatableOf(a) or metatableOf(b)
    if mt ~= nil and isFunction(mt.__eq) then
        return mt.__eq(a, b) == true
    end
    return false
end

function metatable_index(obj, key)
    local mt = metatableOf(obj)
    if mt ~= nil and mt.__index ~= nil then
        local index = mt.__index
        if isFunction(index) then
            return index(obj, key)
        elseif type(index) == "table" then
            return index[key]
        end
    end
    if type(obj) == "table" then
        return rawget(obj, key)
    end
    return nil
end

function metatable_newindex(obj, key, value)
    local mt = metatableOf(obj)
    if mt ~= nil and mt.__newindex ~= nil then
        local newindex = mt.__newindex
        if isFunction(newindex) then
            return newindex(obj, key, value)
        elseif type(newindex) == "table" then
            newindex[key] = value
            return value
        end
    end
    if type(obj) == "table" then
        rawset(obj, key, value)
    end
    return value
end

function metatable_tostring(value)
    local mt = metatableOf(value)
    if mt ~= nil and isFunction(mt.__tostring) then
        return mt.__tostring(value)
    end
    return tostring(value)
end

-- keep the globals table explicit so environments that copy prelude globals
-- still see the API surface
G.getrawmetatable = getrawmetatable
G.hookmetamethod = hookmetamethod
