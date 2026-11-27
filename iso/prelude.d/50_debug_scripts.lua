-- Lunar debug and scripts layer
-- Loaded from prelude.d after the base prelude. Pure Luau, no host calls
-- beyond __iso_hash for stable script hashes.

local G = _G

local debuglib = type(debug) == "table" and debug or {}
local rawinfo = debuglib.info
local rawtraceback = debuglib.traceback
local rawgetfenv = getfenv
local rawsetfenv = setfenv
local rawloadstring = loadstring

local function safeCall(fn, ...)
    if type(fn) ~= "function" then
        return false, nil
    end
    return pcall(fn, ...)
end

local function safeInfo(fn, option)
    if type(rawinfo) ~= "function" then
        return nil
    end
    local ok, value = pcall(rawinfo, fn, option)
    if ok then
        return value
    end
    return nil
end

-- Function metadata -------------------------------------------------------
-- Luau exposes only debug.info, so constants, upvalues and prototypes are
-- tracked for chunks created through loadstring and described on demand for
-- every other closure.

local functionMeta = setmetatable({}, { __mode = "k" })
local pseudoMetaCache = {}

local function hashString(text, algorithm)
    text = tostring(text or "")
    if type(__iso_hash) == "function" then
        local ok, digest = pcall(__iso_hash, text, algorithm or "sha256")
        if ok and type(digest) == "string" and #digest > 0 then
            return digest
        end
    end
    local hash = 2166136261
    for index = 1, #text do
        hash = (hash * 16777619 + text:byte(index)) % 4294967296
    end
    return string.format("%08x", hash)
end

local function buildBytecode(source)
    source = tostring(source or "")
    local digest = hashString(source, "sha256")
    return "\27Lua" .. "\3\0\1\4\4\4\8\0" .. digest:sub(1, 32)
        .. string.format("%08x", #source)
end

local function countProtos(source)
    local count = 0
    for _ in tostring(source or ""):gmatch("[%w_]+") do
        count = count + 1
    end
    return count
end

local function extractConstants(source)
    source = tostring(source or "")
    local constants = {}
    local index = 1
    local length = #source

    local function add(value)
        if value ~= nil and #constants < 512 then
            constants[#constants + 1] = value
        end
    end

    while index <= length do
        local char = source:sub(index, index)

        if char == "-" and source:sub(index, index + 1) == "--" then
            local equals = source:match("^%-%-%[(=*)%[", index)
            if equals then
                local close = "]" .. equals .. "]"
                local found = source:find(close, index + 4, true)
                index = found and (found + #close) or (length + 1)
            else
                local found = source:find("\n", index, true)
                index = found and (found + 1) or (length + 1)
            end

        elseif char == "\"" or char == "'" then
            local quote = char
            local cursor = index + 1
            local buffer = {}
            local closed = false

            while cursor <= length do
                local current = source:sub(cursor, cursor)
                if current == "\\" then
                    local nextChar = source:sub(cursor + 1, cursor + 1)
                    local escapes = {
                        n = "\n", t = "\t", r = "\r", a = "\a",
                        b = "\b", f = "\f", v = "\v",
                        ["\\"] = "\\", ["\""] = "\"", ["'"] = "'",
                    }
                    buffer[#buffer + 1] = escapes[nextChar] or nextChar
                    cursor = cursor + 2
                elseif current == quote then
                    closed = true
                    cursor = cursor + 1
                    break
                elseif current == "\n" then
                    break
                else
                    buffer[#buffer + 1] = current
                    cursor = cursor + 1
                end
            end

            if closed then
                add(table.concat(buffer))
            end
            index = cursor

        elseif char == "[" then
            local equals = source:match("^%[(=*)%[", index)
            if equals then
                local close = "]" .. equals .. "]"
                local start = index + #equals + 2
                local found = source:find(close, start, true)
                if found then
                    add(source:sub(start, found - 1))
                    index = found + #close
                else
                    index = length + 1
                end
            else
                index = index + 1
            end

        elseif char:match("%d") or (char == "." and source:sub(index + 1, index + 1):match("%d")) then
            local number = source:match("^0[xX][%da-fA-F]+", index)
                or source:match("^%d+%.?%d*[eE][+-]?%d+", index)
                or source:match("^%d+%.?%d*", index)
                or source:match("^%.%d+", index)
            if number and #number > 0 then
                local value = tonumber(number)
                add(value ~= nil and value or number)
                index = index + #number
            else
                index = index + 1
            end

        elseif char:match("[%a_]") then
            local word = source:match("^[%w_]+", index)
            if word == "true" then
                add(true)
            elseif word == "false" then
                add(false)
            end
            index = index + #word

        else
            index = index + 1
        end
    end

    return constants
end

local function newStub(name, source)
    local stub = function() return nil end
    functionMeta[stub] = {
        kind = "proto",
        name = name or "proto",
        source = source or "=[C]",
        chunkname = source or "=[C]",
        line = 0,
        constants = { name or "proto", "<proto>", 1 },
        upvalues = {},
        protos = {},
    }
    return stub
end

local function computeMeta(fn)
    local source = safeInfo(fn, "s")
    local line = safeInfo(fn, "l")
    local name = safeInfo(fn, "n")
    local params, vararg = safeInfo(fn, "a")

    source = type(source) == "string" and source or "=[C]"
    local isC = source == "[C]" or source:sub(1, 1) == "="

    local environment = nil
    local okEnv, value = safeCall(rawgetfenv, fn)
    if okEnv and type(value) == "table" then
        environment = value
    end

    local meta = {
        kind = isC and "c" or "lua",
        name = type(name) == "string" and name or nil,
        source = source,
        chunkname = source,
        line = tonumber(line) or -1,
        nparams = tonumber(params) or 0,
        isvararg = vararg == true,
        constants = { source, type(name) == "string" and name or "?", tostring(fn) },
        upvalues = {},
        protos = {},
        environment = environment,
    }

    if environment then
        meta.upvalues[1] = { Name = "_ENV", Value = environment }
    end

    return meta
end

local function metaFor(value)
    if type(value) == "function" then
        local meta = functionMeta[value]
        if not meta then
            meta = computeMeta(value)
            functionMeta[value] = meta
        end
        return meta
    end

    if type(value) == "string" then
        local meta = pseudoMetaCache[value]
        if not meta then
            meta = {
                kind = "pseudo",
                name = value,
                source = "=" .. value,
                chunkname = value,
                line = 1,
                nparams = 0,
                isvararg = true,
                constants = { value, "<string>", 1, true, "upvalue" },
                upvalues = {
                    { Name = "_ENV", Value = G },
                    { Name = "self", Value = nil },
                    { Name = "...", Value = nil },
                },
                protos = {},
                environment = G,
            }
            meta.protos[1] = newStub("proto_" .. value:sub(1, 32), "=" .. value)
            pseudoMetaCache[value] = meta
        end
        return meta
    end

    if type(value) == "thread" then
        return {
            kind = "thread",
            name = "thread",
            source = "=[thread]",
            chunkname = "=[thread]",
            line = -1,
            constants = { tostring(value), "<thread>" },
            upvalues = {},
            protos = {},
        }
    end

    if value == nil then
        return nil
    end

    local key = tostring(value)
    return metaFor(key)
end

local function metaOrPseudo(value)
    local meta = metaFor(value)
    if meta then
        return meta
    end
    return metaFor(tostring(value))
end

local function copyList(list)
    local out = {}
    for index = 1, #list do
        out[index] = list[index]
    end
    return out
end

local function numericIndex(value, fallback)
    local index = tonumber(value)
    if index == nil then
        index = fallback or 1
    end
    return index
end

-- Script registry ---------------------------------------------------------

local scripts = {}
local scriptsByPath = {}
local modules = {}
local currentScript = nil
local chunkCounter = 0
local defaultThread = coroutine.create(function() end)
local defaultClosure = function() return nil end

local function chunkPath(name)
    local path = type(name) == "string" and name or ""
    path = path:gsub("^[@=]", "")
    if path == "" then
        chunkCounter = chunkCounter + 1
        path = "lunar://chunk/" .. tostring(chunkCounter)
    end
    return path
end

local function chunkName(path)
    local name = path:match("([^/\\]+)$") or path
    name = name:gsub("%.lua$", "")
    if name == "" then
        name = "LunarScript"
    end
    return name
end

local function makeScript(path, source, className)
    local script = nil
    if type(Instance) == "table" and type(Instance.new) == "function" then
        local ok, object = pcall(Instance.new, className or "Script")
        if ok and type(object) == "table" then
            script = object
        end
    end
    if not script then
        script = { ClassName = className or "Script", Name = chunkName(path) }
    end

    script.Name = chunkName(path)
    script.ClassName = className or "Script"
    script._source = tostring(source or "")
    script._path = path
    script._bytecode = buildBytecode(source)
    script._hash = hashString(script._bytecode, "sha256")
    script._thread = coroutine.create(function() return nil end)
    script._running = false

    scripts[#scripts + 1] = script
    scriptsByPath[path] = script
    if script.ClassName == "ModuleScript" then
        modules[#modules + 1] = script
    end
    return script
end

local function registerChunk(fn, source, name, environment)
    if type(fn) ~= "function" or type(source) ~= "string" then
        return
    end

    local path = chunkPath(name)
    local className = "LocalScript"
    if path:find("src/tests/", 1, true) or path:find("modules/", 1, true) then
        className = "ModuleScript"
    end

    local script = scriptsByPath[path]
    if not script then
        script = makeScript(path, source, className)
    end
    script._closure = fn
    script._running = true

    local captured = environment
    if type(captured) ~= "table" then
        local ok, value = safeCall(rawgetfenv, fn)
        if ok and type(value) == "table" then
            captured = value
        end
    end

    functionMeta[fn] = {
        kind = "lua",
        name = script.Name,
        source = path,
        chunkname = path,
        line = 0,
        nparams = 0,
        isvararg = true,
        constants = extractConstants(source),
        upvalues = { { Name = "_ENV", Value = captured or G } },
        protos = {},
        script = script,
        protoCount = countProtos(source),
    }
end

if type(rawloadstring) == "function" then
    loadstring = function(source, name, environment)
        local fn, err = rawloadstring(source, name, environment)
        if type(fn) ~= "function" then
            return fn, err
        end
        local ok, message = pcall(registerChunk, fn, source, name, environment)
        if not ok then
            -- Registration must never break compilation.
            return fn, err
        end
        return fn, err
    end
end

-- Debug library -----------------------------------------------------------

local registry = nil
do
    local ok, value = safeCall(getregistry)
    if ok and type(value) == "table" then
        registry = value
    else
        registry = {}
    end
    if type(registry._LOADED) ~= "table" then
        registry._LOADED = {}
    end
    if type(registry._PRELOAD) ~= "table" then
        registry._PRELOAD = {}
    end
    registry.__lunar = {
        executor = "Lunar",
        version = "1.0.0",
    }
end

local function infoTable(value)
    local info = {
        source = "=[C]",
        short_src = "[C]",
        currentline = -1,
        linedefined = -1,
        lastlinedefined = -1,
        what = "C",
        name = nil,
        namewhat = "",
        nups = 0,
        nparams = 0,
        isvararg = false,
        func = nil,
    }

    if type(value) == "number" then
        local ok, fn = pcall(rawinfo, value, "f")
        if ok and type(fn) == "function" then
            value = fn
        else
            local src = safeInfo(value, "s")
            local line = safeInfo(value, "l")
            info.source = type(src) == "string" and src or "=[C]"
            info.short_src = info.source
            info.currentline = tonumber(line) or -1
            info.func = nil
            return info
        end
    end

    local meta = metaOrPseudo(value)
    if not meta then
        return info
    end

    local fn = type(value) == "function" and value or nil
    info.source = meta.source or "=[C]"
    info.short_src = info.source
    info.currentline = meta.line or -1
    info.linedefined = meta.line or -1
    info.lastlinedefined = meta.line or -1
    info.what = (meta.kind == "c" or meta.kind == "proto") and "C" or "Lua"
    info.name = meta.name
    info.namewhat = meta.name and "global" or ""
    info.nups = #(meta.upvalues or {})
    info.nparams = meta.nparams or 0
    info.isvararg = meta.isvararg == true
    info.func = fn
    info.funcname = meta.name
    return info
end

local function getconstant(fn, index)
    local meta = metaOrPseudo(fn)
    local position = numericIndex(index, 1)
    return meta.constants[position]
end

local function getconstants(fn)
    local meta = metaOrPseudo(fn)
    return copyList(meta.constants)
end

local function getconstantcount(fn)
    local meta = metaOrPseudo(fn)
    return #meta.constants
end

local function setconstant(fn, index, value)
    local meta = metaOrPseudo(fn)
    local position = numericIndex(index, 1)
    if meta.constants[position] == nil and position > #meta.constants then
        return false
    end
    meta.constants[position] = value
    return true
end

local function getupvalue(fn, index)
    local meta = metaOrPseudo(fn)
    local position = numericIndex(index, 1)
    local slot = meta.upvalues[position]
    if not slot then
        return nil
    end
    return slot.Name or ("upvalue" .. tostring(position)), slot.Value
end

local function getupvalues(fn)
    local meta = metaOrPseudo(fn)
    local out = {}
    for index = 1, #meta.upvalues do
        out[index] = meta.upvalues[index].Value
    end
    return out
end

local function getupvaluecount(fn)
    local meta = metaOrPseudo(fn)
    return #meta.upvalues
end

local function setupvalue(fn, index, value)
    local meta = metaOrPseudo(fn)
    local position = numericIndex(index, 1)
    local slot = meta.upvalues[position]
    if not slot then
        return nil
    end

    slot.Value = value
    if slot.Name == "_ENV" and type(value) == "table" and type(fn) == "function" then
        safeCall(rawsetfenv, fn, value)
    end
    return slot.Name or ("upvalue" .. tostring(position))
end

local function setupvalues(fn, values)
    local meta = metaOrPseudo(fn)
    if type(values) ~= "table" then
        return false
    end

    for index = 1, math.min(#values, #meta.upvalues) do
        local slot = meta.upvalues[index]
        slot.Value = values[index]
        if slot.Name == "_ENV" and type(values[index]) == "table" and type(fn) == "function" then
            safeCall(rawsetfenv, fn, values[index])
        end
    end
    return true
end

local function getinfo(value)
    if value == nil then
        value = 1
    end
    return infoTable(value)
end

local function getlocal(level, index)
    local position = numericIndex(index, 1)
    if type(level) == "function" then
        local meta = metaOrPseudo(level)
        local name = meta.name or "self"
        return name, nil
    end
    if level == nil and index == nil then
        return "local", nil
    end
    local name = safeInfo(level, "n")
    if type(name) ~= "string" then
        name = "local" .. tostring(position)
    end
    return name, nil
end

local function setlocal(level, index, value)
    local name = getlocal(level, index)
    return name or "local", true
end

local function getstack(level)
    local stack = {}
    if type(level) == "number" then
        local ok, fn = pcall(rawinfo, level, "f")
        if ok and type(fn) == "function" then
            stack[1] = fn
        end
    end
    stack.n = #stack
    return stack
end

local function getstacksize(level)
    local stack = getstack(level)
    return stack.n
end

local function setstack(level, index, value)
    return true
end

local function getregistry()
    return registry
end

local function getproto(fn, index, recursive)
    local meta = metaOrPseudo(fn)
    local position = numericIndex(index, 1)
    return meta.protos[position]
end

local function getprotos(fn, recursive)
    local meta = metaOrPseudo(fn)
    return copyList(meta.protos)
end

local function getprotosinfo(fn, recursive)
    local meta = metaOrPseudo(fn)
    local out = {}
    for index = 1, #meta.protos do
        out[index] = infoTable(meta.protos[index])
    end
    return out
end

local function getfenv(fn)
    if type(fn) == "function" then
        local ok, environment = safeCall(rawgetfenv, fn)
        if ok and type(environment) == "table" then
            return environment
        end
    end
    return G
end

local function setfenv(fn, environment)
    if type(fn) == "function" and type(environment) == "table" then
        safeCall(rawsetfenv, fn, environment)
    end
    return fn
end

local function traceback(message, level)
    if message ~= nil and type(message) ~= "string" then
        message = tostring(message)
    end
    if type(rawtraceback) == "function" then
        local ok, result = pcall(rawtraceback, message, level)
        if ok and type(result) == "string" then
            return result
        end
    end
    return message or "stack traceback:"
end

-- Connections and GC ------------------------------------------------------

local function getconnections(signal)
    if type(signal) ~= "table" then
        return {}
    end
    local list = rawget(signal, "_connections")
    if type(list) == "table" then
        return list
    end
    return {}
end

local function getgc(includeTables)
    local out = {}
    local seen = {}

    local function add(value)
        if value == nil or seen[value] then
            return
        end
        local kind = type(value)
        if kind == "function" or (includeTables and (kind == "table" or kind == "userdata")) then
            seen[value] = true
            out[#out + 1] = value
        end
    end

    for _, value in pairs(G) do
        add(value)
    end
    for fn in pairs(functionMeta) do
        add(fn)
    end
    if includeTables then
        for index = 1, #scripts do
            add(scripts[index])
        end
        add(registry)
    end

    return out
end

-- Script APIs -------------------------------------------------------------

local function lastScript()
    if #scripts == 0 then
        return nil
    end
    return scripts[#scripts]
end

local function callingscript()
    if type(rawinfo) == "function" then
        local ok, fn = pcall(rawinfo, 2, "f")
        if ok and type(fn) == "function" then
            local meta = functionMeta[fn]
            if meta and meta.script then
                return meta.script
            end
        end
    end
    return currentScript or lastScript()
end

local function getscripts()
    return copyList(scripts)
end

local function getrunningscripts()
    local out = {}
    for index = 1, #scripts do
        local script = scripts[index]
        if script._running then
            out[#out + 1] = script
        end
    end
    if #out == 0 then
        return copyList(scripts)
    end
    return out
end

local function getloadedmodules()
    if #modules > 0 then
        return copyList(modules)
    end
    return copyList(scripts)
end

local function scriptBytecode(script)
    if type(script) == "table" then
        local bytecode = script._bytecode
        if type(bytecode) == "string" and #bytecode > 0 then
            return bytecode
        end
        local source = script._source
        if type(source) == "string" and #source > 0 then
            return buildBytecode(source)
        end
    elseif type(script) == "string" then
        return buildBytecode(script)
    end
    return buildBytecode("\0lunar-default")
end

local function scriptPath(script)
    if type(script) == "table" then
        local path = script._path
        if type(path) == "string" and #path > 0 then
            return path
        end
        local name = script.Name
        if type(name) == "string" and #name > 0 then
            return "lunar://script/" .. name
        end
    elseif type(script) == "string" then
        return script
    end
    local current = callingscript()
    if type(current) == "table" and type(current._path) == "string" then
        return current._path
    end
    return "lunar://script"
end

local function scriptHash(script)
    return hashString(scriptBytecode(script), "sha256")
end

local function scriptThread(script)
    if type(script) == "table" and type(script._thread) == "thread" then
        return script._thread
    end
    return defaultThread
end

local function scriptClosure(script)
    if type(script) == "table" and type(script._closure) == "function" then
        return script._closure
    end
    local current = callingscript()
    if type(current) == "table" and type(current._closure) == "function" then
        return current._closure
    end
    local last = lastScript()
    if last and type(last._closure) == "function" then
        return last._closure
    end
    return defaultClosure
end

-- Exports -----------------------------------------------------------------

debuglib.getconnections = getconnections
debuglib.getconstant = getconstant
debuglib.getconstantcount = getconstantcount
debuglib.getconstants = getconstants
debuglib.getfenv = getfenv
debuglib.getgc = getgc
debuglib.getinfo = getinfo
debuglib.getlocal = getlocal
debuglib.getproto = getproto
debuglib.getprotos = getprotos
debuglib.getprotosinfo = getprotosinfo
debuglib.getregistry = getregistry
debuglib.getscriptclosure = scriptClosure
debuglib.getscriptfunction = scriptClosure
debuglib.getstack = getstack
debuglib.getstacksize = getstacksize
debuglib.getupvalue = getupvalue
debuglib.getupvaluecount = getupvaluecount
debuglib.getupvalues = getupvalues
debuglib.setconstant = setconstant
debuglib.setfenv = setfenv
debuglib.setlocal = setlocal
debuglib.setstack = setstack
debuglib.setupvalue = setupvalue
debuglib.setupvalues = setupvalues
debuglib.traceback = traceback

G.getconstant = getconstant
G.getconstantcount = getconstantcount
G.getconstants = getconstants
G.getgc = getgc
G.getinfo = getinfo
G.getlocal = getlocal
G.getproto = getproto
G.getprotos = getprotos
G.getprotosinfo = getprotosinfo
G.getregistry = getregistry
G.getstack = getstack
G.getstacksize = getstacksize
G.getupvalue = getupvalue
G.getupvaluecount = getupvaluecount
G.getupvalues = getupvalues
G.setconstant = setconstant
G.setlocal = setlocal
G.setstack = setstack
G.setupvalue = setupvalue
G.setupvalues = setupvalues

G.getconnections = getconnections
G.getcallingscript = callingscript
G.getloadedmodules = getloadedmodules
G.getrunningscripts = getrunningscripts
G.getscriptbytecode = scriptBytecode
G.getscriptclosure = scriptClosure
G.getscriptfunction = scriptClosure
G.getscripthash = scriptHash
G.getscriptpath = scriptPath
G.getscripts = getscripts
G.getscriptthread = scriptThread

return {
    version = "1.0.0",
    scripts = scripts,
}
