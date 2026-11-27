-- Lunar executor: filesystem + http surface
-- Loaded after prelude.lua; overrides the broken shim bindings there.
-- ASCII only, Luau-safe (no goto, no bitwise operators, no interpolation).

local G = _G
local FS = __iso_fs
local RAW_HTTP = __iso_http

local function export(name, value)
    G[name] = value
    if type(getgenv) == "function" then
        local ok, env = pcall(getgenv)
        if ok and type(env) == "table" and env ~= G then
            env[name] = value
        end
    end
end

local function fail(message)
    error("[Lunar] " .. tostring(message), 3)
end

-- path handling -----------------------------------------------------------

local function normalize(path)
    if type(path) ~= "string" then
        fail("path must be a string")
    end

    if path == "" then
        fail("path must not be empty")
    end

    local clean = path:gsub("\\", "/")
    clean = clean:gsub("//+", "/")

    if clean:match("^%a:/") or clean:sub(1, 1) == "/" then
        fail("absolute paths are not allowed: " .. path)
    end

    local parts = {}

    for segment in clean:gmatch("[^/]+") do
        if segment == ".." then
            fail("path escapes the workspace: " .. path)
        end

        if segment ~= "." then
            parts[#parts + 1] = segment
        end
    end

    if #parts == 0 then
        fail("path resolves to the workspace root: " .. path)
    end

    return table.concat(parts, "/")
end

local function safeNormalize(path)
    local ok, value = pcall(normalize, path)
    if not ok then
        return nil
    end
    return value
end

local function readRaw(path)
    local ok, data = pcall(FS.read, path)
    if ok and type(data) == "string" then
        return data
    end
    return nil
end

local function isFileRaw(path)
    local ok, value = pcall(FS.isfile, path)
    return ok and value == true
end

local function isFolderRaw(path)
    local ok, value = pcall(FS.isfolder, path)
    return ok and value == true
end

local function stringify(data)
    if type(data) == "string" then
        return data
    end

    if type(data) == "number" or type(data) == "boolean" then
        return tostring(data)
    end

    return nil
end

-- filesystem --------------------------------------------------------------

local function writefile(path, data)
    local target = normalize(path)
    local payload = stringify(data)

    if payload == nil then
        fail("writefile: data must be a string")
    end

    if not FS.write(target, payload, false) then
        fail("writefile: unable to write " .. target)
    end
end

local function appendfile(path, data)
    local target = normalize(path)
    local payload = stringify(data)

    if payload == nil then
        fail("appendfile: data must be a string")
    end

    if not FS.write(target, payload, true) then
        fail("appendfile: unable to append to " .. target)
    end
end

local function readfile(path)
    local target = normalize(path)

    if not isFileRaw(target) then
        fail("readfile: file does not exist (" .. target .. ")")
    end

    local data = readRaw(target)

    if data == nil then
        fail("readfile: unable to read " .. target)
    end

    return data
end

local function isfile(path)
    local target = safeNormalize(path)
    if not target then
        return false
    end
    return isFileRaw(target)
end

local function isfolder(path)
    local target = safeNormalize(path)
    if not target then
        return false
    end
    return isFolderRaw(target)
end

local function makefolder(path)
    local target = normalize(path)

    if isFileRaw(target) then
        fail("makefolder: a file already exists at " .. target)
    end

    if isFolderRaw(target) then
        return
    end

    if not FS.mkdir(target) then
        fail("makefolder: unable to create " .. target)
    end
end

local function delfile(path)
    local target = safeNormalize(path)

    if not target then
        return false
    end

    if not isFileRaw(target) then
        return false
    end

    return FS.delete(target, false) == true
end

local function delfolder(path)
    local target = safeNormalize(path)

    if not target then
        return false
    end

    if not isFolderRaw(target) then
        return false
    end

    local entries = FS.list(target)

    if type(entries) == "table" then
        for _, entry in ipairs(entries) do
            local name = tostring(entry)
            local child = target .. "/" .. name

            if isFolderRaw(child) then
                delfolder(child)
            else
                pcall(FS.delete, child, false)
            end
        end
    end

    return FS.delete(target, true) == true
end

local function listfiles(folder)
    local target = ""

    if folder ~= nil and folder ~= "" then
        target = normalize(folder)

        if not isFolderRaw(target) then
            fail("listfiles: folder does not exist (" .. target .. ")")
        end
    end

    local entries = FS.list(target)
    local out = {}

    if type(entries) == "table" then
        for _, entry in ipairs(entries) do
            local name = tostring(entry)

            if target == "" then
                out[#out + 1] = name
            else
                out[#out + 1] = target .. "/" .. name
            end
        end
    end

    table.sort(out)

    return out
end

local function getfilesize(path)
    local target = safeNormalize(path)

    if not target then
        return 0
    end

    local ok, size = pcall(FS.size, target)

    if ok and type(size) == "number" then
        return size
    end

    return 0
end

local function getfileextension(path)
    if type(path) ~= "string" then
        return ""
    end

    local name = path:match("([^/\\]+)$") or path
    local extension = name:match("%.([^%.]+)$")

    if extension and extension ~= "" then
        return extension
    end

    return ""
end

local function loadfile(path)
    local target = safeNormalize(path)

    if not target then
        return nil, "loadfile: invalid path"
    end

    if not isFileRaw(target) then
        return nil, "loadfile: file does not exist (" .. target .. ")"
    end

    local source = readRaw(target)

    if source == nil then
        return nil, "loadfile: unable to read " .. target
    end

    if type(loadstring) ~= "function" then
        return nil, "loadfile: loadstring unavailable"
    end

    local chunk, compileError = loadstring(source, "@" .. target)

    if not chunk then
        return nil, compileError or ("loadfile: failed to compile " .. target)
    end

    return chunk
end

local function dofile(path)
    local chunk, loadError = loadfile(path)

    if not chunk then
        error(loadError or "dofile: unable to load file", 2)
    end

    return chunk()
end

local CUSTOM_ASSET_DIR = "customassets"

local function getcustomasset(path)
    local target = normalize(path)

    if not isFileRaw(target) then
        fail("getcustomasset: file does not exist (" .. target .. ")")
    end

    local stored = CUSTOM_ASSET_DIR .. "/" .. target

    if stored ~= target then
        local data = readRaw(target) or ""

        if not isFolderRaw(CUSTOM_ASSET_DIR) then
            pcall(FS.mkdir, CUSTOM_ASSET_DIR)
        end

        FS.write(stored, data, false)
    end

    return "rbxasset://" .. stored
end

local function getasset(source)
    if type(source) == "number" then
        return "rbxassetid://" .. tostring(source)
    end

    if type(source) ~= "string" then
        fail("getasset: expected an asset id or relative path")
    end

    if source:match("^%d+$") then
        return "rbxassetid://" .. source
    end

    if source:match("^rbxassetid://") or source:match("^rbxasset://") then
        return source
    end

    if isfile(source) then
        return getcustomasset(source)
    end

    return "rbxassetid://" .. source
end

local function roundtrip(path, payload)
    payload = payload or ("lunar-roundtrip:" .. tostring(os.clock()))

    local wrote, writeError = pcall(writefile, path, payload)

    if not wrote then
        return false, tostring(writeError)
    end

    local readOk, data = pcall(readfile, path)

    pcall(delfile, path)

    if not readOk then
        return false, tostring(data)
    end

    if data ~= payload then
        return false, "roundtrip payload mismatch"
    end

    return true, data
end

-- json helpers (local only; JSONEncode/JSONDecode belong to another module) --

local JSON_NULL = {}

local function jsonEncode(value)
    local kind = type(value)

    if value == nil or value == JSON_NULL then
        return "null"
    end

    if kind == "boolean" then
        return value and "true" or "false"
    end

    if kind == "number" then
        if value ~= value or value == math.huge or value == -math.huge then
            return "null"
        end
        return tostring(value)
    end

    if kind == "string" then
        local escaped = value:gsub('[%c\\"]', function(char)
            if char == '"' then return '\\"' end
            if char == "\\" then return "\\\\" end
            if char == "\b" then return "\\b" end
            if char == "\f" then return "\\f" end
            if char == "\n" then return "\\n" end
            if char == "\r" then return "\\r" end
            if char == "\t" then return "\\t" end
            return string.format("\\u%04x", char:byte())
        end)
        return '"' .. escaped .. '"'
    end

    if kind ~= "table" then
        return jsonEncode(tostring(value))
    end

    local count = 0
    local highest = 0

    for key in pairs(value) do
        count = count + 1

        if type(key) == "number" and key > highest then
            highest = key
        end
    end

    if count > 0 and highest == count then
        local items = {}

        for index = 1, count do
            items[index] = jsonEncode(value[index])
        end

        return "[" .. table.concat(items, ",") .. "]"
    end

    local fields = {}

    for key, item in pairs(value) do
        fields[#fields + 1] = jsonEncode(tostring(key)) .. ":" .. jsonEncode(item)
    end

    return "{" .. table.concat(fields, ",") .. "}"
end

local function jsonDecode(text)
    if type(text) ~= "string" then
        return nil, "jsonDecode: expected a string"
    end

    local position = 1
    local length = #text

    local function skip()
        while position <= length do
            local char = text:sub(position, position)

            if char == " " or char == "\t" or char == "\n" or char == "\r" then
                position = position + 1
            else
                break
            end
        end
    end

    local parseValue

    local function parseString()
        position = position + 1
        local buffer = {}

        while position <= length do
            local char = text:sub(position, position)

            if char == '"' then
                position = position + 1
                return table.concat(buffer)
            end

            if char == "\\" then
                local marker = text:sub(position + 1, position + 1)
                local escapes = {
                    ['"'] = '"',
                    ["\\"] = "\\",
                    ["/"] = "/",
                    b = "\b",
                    f = "\f",
                    n = "\n",
                    r = "\r",
                    t = "\t"
                }

                if escapes[marker] then
                    buffer[#buffer + 1] = escapes[marker]
                    position = position + 2
                elseif marker == "u" then
                    local code = tonumber(text:sub(position + 2, position + 5), 16)

                    if code and type(utf8) == "table" and type(utf8.char) == "function" then
                        buffer[#buffer + 1] = utf8.char(code)
                    else
                        buffer[#buffer + 1] = "?"
                    end

                    position = position + 6
                else
                    position = position + 1
                end
            else
                buffer[#buffer + 1] = char
                position = position + 1
            end
        end

        return nil
    end

    local function parseNumber()
        local start = position

        while position <= length do
            local char = text:sub(position, position)

            if char:match("[%-%+%d%.eE]") then
                position = position + 1
            else
                break
            end
        end

        return tonumber(text:sub(start, position - 1))
    end

    parseValue = function()
        skip()

        local char = text:sub(position, position)

        if char == "{" then
            position = position + 1
            local object = {}
            skip()

            if text:sub(position, position) == "}" then
                position = position + 1
                return object
            end

            while true do
                skip()

                if text:sub(position, position) ~= '"' then
                    return nil, "jsonDecode: expected object key"
                end

                local key = parseString()
                skip()

                if text:sub(position, position) ~= ":" then
                    return nil, "jsonDecode: expected colon"
                end

                position = position + 1

                local value, valueError = parseValue()

                if valueError then
                    return nil, valueError
                end

                object[key] = value
                skip()

                local separator = text:sub(position, position)

                if separator == "," then
                    position = position + 1
                elseif separator == "}" then
                    position = position + 1
                    return object
                else
                    return nil, "jsonDecode: expected , or }"
                end
            end
        end

        if char == "[" then
            position = position + 1
            local array = {}
            skip()

            if text:sub(position, position) == "]" then
                position = position + 1
                return array
            end

            while true do
                local value, valueError = parseValue()

                if valueError then
                    return nil, valueError
                end

                array[#array + 1] = value
                skip()

                local separator = text:sub(position, position)

                if separator == "," then
                    position = position + 1
                elseif separator == "]" then
                    position = position + 1
                    return array
                else
                    return nil, "jsonDecode: expected , or ]"
                end
            end
        end

        if char == '"' then
            return parseString()
        end

        if text:sub(position, position + 3) == "true" then
            position = position + 4
            return true
        end

        if text:sub(position, position + 4) == "false" then
            position = position + 5
            return false
        end

        if text:sub(position, position + 3) == "null" then
            position = position + 4
            return JSON_NULL
        end

        return parseNumber()
    end

    local value, decodeError = parseValue()

    if decodeError then
        return nil, decodeError
    end

    skip()

    if position <= length then
        return nil, "jsonDecode: trailing data"
    end

    return value
end

-- http --------------------------------------------------------------------

local STATUS_TEXT = {
    [200] = "OK",
    [201] = "Created",
    [202] = "Accepted",
    [204] = "No Content",
    [206] = "Partial Content",
    [301] = "Moved Permanently",
    [302] = "Found",
    [303] = "See Other",
    [304] = "Not Modified",
    [307] = "Temporary Redirect",
    [308] = "Permanent Redirect",
    [400] = "Bad Request",
    [401] = "Unauthorized",
    [403] = "Forbidden",
    [404] = "Not Found",
    [405] = "Method Not Allowed",
    [408] = "Request Timeout",
    [409] = "Conflict",
    [410] = "Gone",
    [413] = "Payload Too Large",
    [415] = "Unsupported Media Type",
    [418] = "I'm a teapot",
    [422] = "Unprocessable Entity",
    [429] = "Too Many Requests",
    [500] = "Internal Server Error",
    [501] = "Not Implemented",
    [502] = "Bad Gateway",
    [503] = "Service Unavailable",
    [504] = "Gateway Timeout"
}

local function statusText(code)
    local known = STATUS_TEXT[code]

    if known then
        return known
    end

    if code >= 200 and code < 300 then
        return "OK"
    end

    if code >= 300 and code < 400 then
        return "Redirect"
    end

    if code >= 400 and code < 500 then
        return "Client Error"
    end

    if code >= 500 and code < 600 then
        return "Server Error"
    end

    return "Unknown"
end

local HEADER_MT = {
    __index = function(self, key)
        if type(key) ~= "string" then
            return nil
        end

        local lowered = key:lower()

        for header, value in pairs(self) do
            if type(header) == "string" and header:lower() == lowered then
                return value
            end
        end

        return nil
    end
}

local function normalizeHeaders(headers)
    local out = setmetatable({}, HEADER_MT)

    if type(headers) == "string" then
        for line in headers:gmatch("[^\r\n]+") do
            local name, value = line:match("^%s*([^:]+):%s*(.-)%s*$")

            if name then
                out[name] = value
            end
        end

        return out
    end

    if type(headers) ~= "table" then
        return out
    end

    for name, value in pairs(headers) do
        if type(name) == "string" then
            if type(value) == "table" then
                local items = {}

                for _, item in ipairs(value) do
                    items[#items + 1] = tostring(item)
                end

                out[name] = table.concat(items, ", ")
            elseif value ~= nil then
                out[name] = tostring(value)
            end
        end
    end

    return out
end

local function normalizeBody(body)
    if body == nil then
        return nil
    end

    if type(body) == "string" then
        return body
    end

    if type(body) == "table" then
        return jsonEncode(body)
    end

    return tostring(body)
end

local function buildResponse(raw)
    local status = tonumber(raw.Status or raw.StatusCode or raw.status or raw.statusCode) or 0
    local body = raw.Body

    if body == nil then
        body = raw.body
    end

    if body == nil then
        body = ""
    elseif type(body) ~= "string" then
        body = tostring(body)
    end

    local headers = raw.Headers or raw.headers

    if type(headers) ~= "table" then
        headers = {}
    end

    return {
        Status = status,
        StatusCode = status,
        StatusMessage = raw.StatusMessage or raw.statusMessage or statusText(status),
        Body = body,
        Headers = setmetatable(headers, HEADER_MT),
        Success = status >= 200 and status < 300
    }
end

local function httpRaw(url, method, headers, body)
    if type(url) ~= "string" or url == "" then
        return nil, "request: missing Url"
    end

    local attempts = 0
    local lastError = nil

    while attempts < 2 do
        attempts = attempts + 1
        local ok, response = pcall(RAW_HTTP, url, method or "GET", headers or {}, body)

        if ok and type(response) == "table" then
            return response
        end

        lastError = ok and "request: empty response" or tostring(response)
    end

    return nil, lastError
end

-- Some callers build their option string JS-style (single quotes, bare keys).
-- Rewrite that into strict JSON before handing it to the decoder.
local function toJsonish(text)
    local out = {}
    local index = 1
    local length = #text

    while index <= length do
        local char = text:sub(index, index)

        if char == "'" then
            out[#out + 1] = '"'
            index = index + 1

            while index <= length do
                local inner = text:sub(index, index)

                if inner == "\\" then
                    local marker = text:sub(index + 1, index + 1)

                    if marker == "'" then
                        out[#out + 1] = "'"
                        index = index + 2
                    elseif marker == '"' then
                        out[#out + 1] = '\\"'
                        index = index + 2
                    else
                        out[#out + 1] = inner .. marker
                        index = index + 2
                    end
                elseif inner == "'" then
                    out[#out + 1] = '"'
                    index = index + 1
                    break
                elseif inner == '"' then
                    out[#out + 1] = '\\"'
                    index = index + 1
                else
                    out[#out + 1] = inner
                    index = index + 1
                end
            end
        elseif char == '"' then
            out[#out + 1] = char
            index = index + 1

            while index <= length do
                local inner = text:sub(index, index)
                out[#out + 1] = inner
                index = index + 1

                if inner == "\\" and index <= length then
                    out[#out + 1] = text:sub(index, index)
                    index = index + 1
                elseif inner == '"' then
                    break
                end
            end
        else
            out[#out + 1] = char
            index = index + 1
        end
    end

    local rewritten = table.concat(out)

    rewritten = rewritten:gsub("([{,])%s*([%a_][%w_%.%-]*)%s*[:=]", function(prefix, key)
        return prefix .. '"' .. key .. '":'
    end)

    rewritten = rewritten:gsub(",%s*([}%]])", "%1")

    return rewritten
end

local function parseOptions(options)
    if type(options) == "table" then
        return options
    end

    if type(options) ~= "string" then
        return nil, "request: options must be a table or a string"
    end

    if options:match("^%s*https?://") then
        return { Url = options, Method = "GET" }
    end

    if type(loadstring) == "function" then
        local chunk = loadstring("return " .. options)

        if chunk then
            local ok, value = pcall(chunk)

            if ok and type(value) == "table" then
                return value
            end
        end
    end

    local ok, value = pcall(jsonDecode, options)

    if ok and type(value) == "table" then
        return value
    end

    local rewrittenOk, rewritten = pcall(toJsonish, options)

    if rewrittenOk and type(rewritten) == "string" then
        local decodedOk, decoded = pcall(jsonDecode, rewritten)

        if decodedOk and type(decoded) == "table" then
            return decoded
        end
    end

    return nil, "request: unable to parse options"
end

local function request(options)
    local config, configError = parseOptions(options)

    if not config then
        return nil, configError
    end

    local url = config.Url or config.url or config.URL

    if type(url) ~= "string" or url == "" then
        return nil, "request: missing Url"
    end

    local method = tostring(config.Method or config.method or "GET"):upper()
    local headers = normalizeHeaders(config.Headers or config.headers)
    local body = normalizeBody(config.Body or config.body)
    local raw, rawError = httpRaw(url, method, headers, body)

    if not raw then
        return nil, rawError
    end

    return buildResponse(raw)
end

local function httpget(url, headers)
    if type(url) == "table" then
        local response = request(url)
        return response and response.Body or nil
    end

    local response = request({
        Url = url,
        Method = "GET",
        Headers = headers
    })

    return response and response.Body or nil
end

local function httppost(url, body, headers)
    if type(url) == "table" then
        local response = request(url)
        return response and response.Body or nil
    end

    local response = request({
        Url = url,
        Method = "POST",
        Headers = headers,
        Body = body
    })

    return response and response.Body or nil
end

local function httpget_async(url, callback, headers)
    local body = httpget(url, headers)

    if type(callback) == "function" then
        pcall(callback, body)
    end

    return body
end

local function httppost_async(url, body, callback, headers)
    local result = httppost(url, body, headers)

    if type(callback) == "function" then
        pcall(callback, result)
    end

    return result
end

local function getrequest(url, headers)
    return httpget(url, headers)
end

local function postrequest(url, body, headers)
    return httppost(url, body, headers)
end

local function request_body(value)
    if type(value) ~= "table" then
        return normalizeBody(value)
    end

    if value.Body ~= nil or value.body ~= nil then
        return normalizeBody(value.Body or value.body)
    end

    return normalizeBody(value)
end

local function request_headers(value)
    if type(value) ~= "table" then
        return normalizeHeaders(nil)
    end

    local headers = value.Headers or value.headers

    if headers ~= nil then
        return normalizeHeaders(headers)
    end

    return normalizeHeaders(value)
end

local function request_response(value)
    if type(value) ~= "table" then
        return nil
    end

    return buildResponse(value)
end

local function request_status(value)
    if type(value) ~= "table" then
        return 0
    end

    local status = value.Status
        or value.StatusCode
        or value.status
        or value.statusCode

    return tonumber(status) or 0
end

-- exports -----------------------------------------------------------------

export("writefile", writefile)
export("appendfile", appendfile)
export("readfile", readfile)
export("isfile", isfile)
export("isfolder", isfolder)
export("makefolder", makefolder)
export("delfile", delfile)
export("delfolder", delfolder)
export("listfiles", listfiles)
export("getfilesize", getfilesize)
export("getfileextension", getfileextension)
export("loadfile", loadfile)
export("dofile", dofile)
export("getcustomasset", getcustomasset)
export("getasset", getasset)
export("roundtrip", roundtrip)
export("getfilecontents", readfile)
export("setfilecontents", writefile)

export("request", request)
export("http_request", request)
export("httpget", httpget)
export("http_get", httpget)
export("httppost", httppost)
export("http_post", httppost)
export("httpget_async", httpget_async)
export("httppost_async", httppost_async)
export("getrequest", getrequest)
export("postrequest", postrequest)
export("request_body", request_body)
export("request_headers", request_headers)
export("request_response", request_response)
export("request_status", request_status)
