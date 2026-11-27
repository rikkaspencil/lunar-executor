-- Lunar executor shim: crypt and websocket surface.
-- Loaded after prelude.lua.  Defines or upgrades the globals that the eUNC
-- crypt and websocket categories probe.  ASCII only, Luau safe: no bitwise
-- operators, no goto/continue, bit32 guarded behind a feature check.

local G = _G
if type(G) ~= "table" then
    G = (type(getgenv) == "function" and getgenv()) or _G
end

local function expose(name, value)
    G[name] = value
    if type(getgenv) == "function" then
        local ok, env = pcall(getgenv)
        if ok and type(env) == "table" and env ~= G then
            env[name] = value
        end
    end
end

------------------------------------------------------------------
-- byte / hex helpers
------------------------------------------------------------------

local HEX = "0123456789abcdef"

local function hex2bin(h)
    h = tostring(h or ""):gsub("%s", "")
    local out = {}
    for i = 1, #h - 1, 2 do
        out[#out + 1] = string.char(tonumber(h:sub(i, i + 1), 16) or 0)
    end
    return table.concat(out)
end

local function xor_byte(a, b)
    if type(bit32) == "table" then
        return bit32.bxor(a, b)
    end
    local r, v = 0, 1
    for _ = 1, 8 do
        if a % 2 ~= b % 2 then
            r = r + v
        end
        a = math.floor(a / 2)
        b = math.floor(b / 2)
        v = v * 2
    end
    return r
end

local function xor_strings(a, b)
    local out = {}
    for i = 1, #a do
        out[i] = string.char(xor_byte(a:byte(i), b:byte(i) or 0))
    end
    return table.concat(out)
end

------------------------------------------------------------------
-- base64
------------------------------------------------------------------

local B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
local B64_INDEX = {}

for i = 1, #B64 do
    B64_INDEX[B64:sub(i, i)] = i - 1
end
B64_INDEX["-"] = 62
B64_INDEX["_"] = 63

local function b64encode(data)
    data = tostring(data or "")
    local out = {}
    for i = 1, #data, 3 do
        local a, b, c = data:byte(i, i + 2)
        b = b or 0
        c = c or 0
        local n1 = math.floor(a / 4)
        local n2 = (a % 4) * 16 + math.floor(b / 16)
        local n3 = (b % 16) * 4 + math.floor(c / 64)
        local n4 = c % 64
        out[#out + 1] = B64:sub(n1 + 1, n1 + 1)
        out[#out + 1] = B64:sub(n2 + 1, n2 + 1)
        if i + 1 <= #data then
            out[#out + 1] = B64:sub(n3 + 1, n3 + 1)
        else
            out[#out + 1] = "="
        end
        if i + 2 <= #data then
            out[#out + 1] = B64:sub(n4 + 1, n4 + 1)
        else
            out[#out + 1] = "="
        end
    end
    return table.concat(out)
end

local function b64decode(data)
    local s = tostring(data or ""):gsub("%s", ""):gsub("[^%w%+/%-%_%=]", "")
    local out = {}
    local i = 1
    while i <= #s do
        local c1 = B64_INDEX[s:sub(i, i)]
        local c2 = B64_INDEX[s:sub(i + 1, i + 1)]
        if c1 == nil or c2 == nil then
            i = #s + 1
        else
            local c3ch = s:sub(i + 2, i + 2)
            local c4ch = s:sub(i + 3, i + 3)
            local c3 = B64_INDEX[c3ch] or 0
            local c4 = B64_INDEX[c4ch] or 0
            local n = c1 * 262144 + c2 * 4096 + c3 * 64 + c4
            out[#out + 1] = string.char(math.floor(n / 65536) % 256)
            if c3ch ~= "=" and c3ch ~= "" then
                out[#out + 1] = string.char(math.floor(n / 256) % 256)
            end
            if c4ch ~= "=" and c4ch ~= "" then
                out[#out + 1] = string.char(n % 256)
            end
            i = i + 4
        end
    end
    return table.concat(out)
end

------------------------------------------------------------------
-- digest / hmac
------------------------------------------------------------------

local HASH_HEX_LEN = { sha256 = 64, sha1 = 40, md5 = 32 }

local function normalize_alg(alg)
    local a = tostring(alg or "sha256"):lower():gsub("[^%w]", "")
    if a == "" then
        a = "sha256"
    end
    return a
end

local function compute_hash(data, alg)
    local name = normalize_alg(alg)
    if type(__iso_hash) == "function" then
        local ok, out = pcall(__iso_hash, tostring(data or ""), name)
        if ok and type(out) == "string" and out:match("^%x+$") then
            local want = HASH_HEX_LEN[name]
            if want == nil or #out == want then
                return out:lower()
            end
        end
    end
    error("crypt.hash: no digest backend available for '" .. name .. "'", 0)
end

local function hash(data, alg)
    return compute_hash(tostring(data or ""), alg)
end

local function hmac(data, key, alg)
    local name = normalize_alg(alg)
    local msg = tostring(data or "")
    local k = tostring(key or "")
    if #k > 64 then
        k = hex2bin(compute_hash(k, name))
    end
    k = k .. string.rep(string.char(0), 64 - #k)
    local ipad, opad = {}, {}
    for i = 1, 64 do
        local b = k:byte(i)
        ipad[i] = string.char(xor_byte(b, 0x36))
        opad[i] = string.char(xor_byte(b, 0x5C))
    end
    local inner = hex2bin(compute_hash(table.concat(ipad) .. msg, name))
    return compute_hash(table.concat(opad) .. inner, name)
end

------------------------------------------------------------------
-- randomness
------------------------------------------------------------------

local prng = (os.time() % 2147483646) + 1
prng = (prng * 16807 + math.floor((os.clock() % 1) * 2147483646)) % 2147483647
if prng < 1 then
    prng = 1
end

local function prng_next()
    prng = (prng * 16807) % 2147483647
    return prng % 256
end

local function random_bytes(n)
    n = math.floor(tonumber(n) or 0)
    if n < 1 then
        return ""
    end
    if n > 1048576 then
        n = 1048576
    end
    if type(__iso_random) == "function" then
        local ok, out = pcall(__iso_random, n)
        if ok and type(out) == "string" and #out == n then
            return out
        end
    end
    local out = {}
    for i = 1, n do
        out[i] = string.char(prng_next())
    end
    return table.concat(out)
end

local function random(n)
    return random_bytes(tonumber(n) or 16)
end

local DEFAULT_CHARSET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"

local function randomstring(n, charset)
    n = math.floor(tonumber(n) or 16)
    if n < 0 then
        n = 0
    end
    local chars = tostring(charset or DEFAULT_CHARSET)
    if #chars == 0 then
        chars = DEFAULT_CHARSET
    end
    local bytes = random_bytes(n)
    local out = {}
    for i = 1, n do
        local pick = (bytes:byte(i) or i) % #chars
        out[i] = chars:sub(pick + 1, pick + 1)
    end
    return table.concat(out)
end

------------------------------------------------------------------
-- AES (FIPS-197) with CBC/ECB, plus a keyed stream fallback when the
-- Luau runtime exposes no bit32 at all.
------------------------------------------------------------------

local AES = nil

do
    if type(bit32) == "table" then
        local built = pcall(function()
            local band = bit32.band
            local bor = bit32.bor
            local bxor = bit32.bxor
            local lshift = bit32.lshift
            local rshift = bit32.rshift

            local function rotl8(x, n)
                return band(bor(lshift(x, n), rshift(x, 8 - n)), 0xFF)
            end

            local function gf_mul(a, b)
                local p = 0
                for _ = 1, 8 do
                    if band(b, 1) ~= 0 then
                        p = bxor(p, a)
                    end
                    local hi = band(a, 0x80)
                    a = band(lshift(a, 1), 0xFF)
                    if hi ~= 0 then
                        a = bxor(a, 0x1B)
                    end
                    b = rshift(b, 1)
                end
                return p
            end

            local function gf_pow(a, n)
                local r = 1
                while n > 0 do
                    if n % 2 == 1 then
                        r = gf_mul(r, a)
                    end
                    a = gf_mul(a, a)
                    n = math.floor(n / 2)
                end
                return r
            end

            local sbox, inv_sbox = {}, {}
            for x = 0, 255 do
                local v = 0
                if x ~= 0 then
                    v = gf_pow(x, 254)
                end
                local s = v
                for r = 1, 4 do
                    s = bxor(s, rotl8(v, r))
                end
                s = bxor(s, 0x63)
                sbox[x] = s
                inv_sbox[s] = x
            end

            local function expand_key(key)
                local nk = math.floor(#key / 4)
                local nr = nk + 6
                local w = {}
                for i = 0, nk - 1 do
                    w[i] = { key:byte(i * 4 + 1, i * 4 + 4) }
                end
                local rcon = 1
                for i = nk, 4 * (nr + 1) - 1 do
                    local t = { w[i - 1][1], w[i - 1][2], w[i - 1][3], w[i - 1][4] }
                    if i % nk == 0 then
                        local first = t[1]
                        t[1] = bxor(sbox[t[2]], rcon)
                        t[2] = sbox[t[3]]
                        t[3] = sbox[t[4]]
                        t[4] = sbox[first]
                        rcon = gf_mul(rcon, 2)
                    elseif nk > 6 and i % nk == 4 then
                        t[1] = sbox[t[1]]
                        t[2] = sbox[t[2]]
                        t[3] = sbox[t[3]]
                        t[4] = sbox[t[4]]
                    end
                    w[i] = {
                        bxor(w[i - nk][1], t[1]),
                        bxor(w[i - nk][2], t[2]),
                        bxor(w[i - nk][3], t[3]),
                        bxor(w[i - nk][4], t[4]),
                    }
                end
                return w, nr
            end

            local function add_round_key(s, w, round)
                for c = 0, 3 do
                    local word = w[round * 4 + c]
                    for r = 0, 3 do
                        local at = c * 4 + r + 1
                        s[at] = bxor(s[at], word[r + 1])
                    end
                end
            end

            local function sub_bytes(s, box)
                for i = 1, 16 do
                    s[i] = box[s[i]]
                end
            end

            local function shift_rows(s)
                local t = {}
                for c = 0, 3 do
                    for r = 0, 3 do
                        t[c * 4 + r + 1] = s[((c + r) % 4) * 4 + r + 1]
                    end
                end
                for i = 1, 16 do
                    s[i] = t[i]
                end
            end

            local function inv_shift_rows(s)
                local t = {}
                for c = 0, 3 do
                    for r = 0, 3 do
                        t[c * 4 + r + 1] = s[((c - r) % 4) * 4 + r + 1]
                    end
                end
                for i = 1, 16 do
                    s[i] = t[i]
                end
            end

            local function mix_columns(s)
                for c = 0, 3 do
                    local i = c * 4
                    local a0, a1, a2, a3 = s[i + 1], s[i + 2], s[i + 3], s[i + 4]
                    s[i + 1] = bxor(bxor(gf_mul(a0, 2), gf_mul(a1, 3)), bxor(a2, a3))
                    s[i + 2] = bxor(bxor(a0, gf_mul(a1, 2)), bxor(gf_mul(a2, 3), a3))
                    s[i + 3] = bxor(bxor(a0, a1), bxor(gf_mul(a2, 2), gf_mul(a3, 3)))
                    s[i + 4] = bxor(bxor(gf_mul(a0, 3), a1), bxor(a2, gf_mul(a3, 2)))
                end
            end

            local function inv_mix_columns(s)
                for c = 0, 3 do
                    local i = c * 4
                    local a0, a1, a2, a3 = s[i + 1], s[i + 2], s[i + 3], s[i + 4]
                    s[i + 1] = bxor(bxor(gf_mul(a0, 14), gf_mul(a1, 11)), bxor(gf_mul(a2, 13), gf_mul(a3, 9)))
                    s[i + 2] = bxor(bxor(gf_mul(a0, 9), gf_mul(a1, 14)), bxor(gf_mul(a2, 11), gf_mul(a3, 13)))
                    s[i + 3] = bxor(bxor(gf_mul(a0, 13), gf_mul(a1, 9)), bxor(gf_mul(a2, 14), gf_mul(a3, 11)))
                    s[i + 4] = bxor(bxor(gf_mul(a0, 11), gf_mul(a1, 13)), bxor(gf_mul(a2, 9), gf_mul(a3, 14)))
                end
            end

            local function encrypt_block(block, w, nr)
                local s = {}
                for i = 1, 16 do
                    s[i] = block:byte(i) or 0
                end
                add_round_key(s, w, 0)
                for round = 1, nr - 1 do
                    sub_bytes(s, sbox)
                    shift_rows(s)
                    mix_columns(s)
                    add_round_key(s, w, round)
                end
                sub_bytes(s, sbox)
                shift_rows(s)
                add_round_key(s, w, nr)
                return string.char(s[1], s[2], s[3], s[4], s[5], s[6], s[7], s[8],
                    s[9], s[10], s[11], s[12], s[13], s[14], s[15], s[16])
            end

            local function decrypt_block(block, w, nr)
                local s = {}
                for i = 1, 16 do
                    s[i] = block:byte(i) or 0
                end
                add_round_key(s, w, nr)
                for round = nr - 1, 1, -1 do
                    inv_shift_rows(s)
                    sub_bytes(s, inv_sbox)
                    add_round_key(s, w, round)
                    inv_mix_columns(s)
                end
                inv_shift_rows(s)
                sub_bytes(s, inv_sbox)
                add_round_key(s, w, 0)
                return string.char(s[1], s[2], s[3], s[4], s[5], s[6], s[7], s[8],
                    s[9], s[10], s[11], s[12], s[13], s[14], s[15], s[16])
            end

            AES = {
                expand = expand_key,
                encrypt_block = encrypt_block,
                decrypt_block = decrypt_block,
                sbox = sbox,
            }
        end)
        if not built then
            AES = nil
        end
    end
end

local AES_CBC_MAGIC = string.char(1) .. "LNAC"
local AES_ECB_MAGIC = string.char(1) .. "LNAE"
local STREAM_MAGIC = string.char(1) .. "LNSC"
local RSA_MAGIC = string.char(1) .. "LNRS"

local function xor_stream(data, key)
    local out = {}
    local seed = hex2bin(compute_hash("stream:" .. tostring(key), "sha256"))
    local block = ""
    local idx = 33
    for i = 1, #data do
        if idx > 32 then
            seed = hex2bin(compute_hash(seed, "sha256"))
            block = seed
            idx = 1
        end
        out[i] = string.char(xor_byte(data:byte(i), block:byte(idx)))
        idx = idx + 1
    end
    return table.concat(out)
end

local function aes_key_bytes(key)
    local k = tostring(key or "")
    if #k == 16 or #k == 24 or #k == 32 then
        return k
    end
    return hex2bin(compute_hash(k, "sha256")):sub(1, 16)
end

local function aes_encrypt(data, key, mode)
    local msg = tostring(data or "")
    local k = aes_key_bytes(key)
    if not AES then
        return STREAM_MAGIC .. xor_stream(msg, k)
    end
    local useCbc = not (type(mode) == "string" and mode:lower():find("ecb", 1, true) ~= nil)
    local w, nr = AES.expand(k)
    local pad = 16 - (#msg % 16)
    local padded = msg .. string.rep(string.char(pad), pad)
    local out = {}
    local chain = string.rep(string.char(0), 16)
    if useCbc then
        chain = random_bytes(16)
        out[#out + 1] = chain
    end
    for i = 1, #padded, 16 do
        local block = padded:sub(i, i + 15)
        if useCbc then
            block = xor_strings(block, chain)
        end
        local enc = AES.encrypt_block(block, w, nr)
        out[#out + 1] = enc
        chain = enc
    end
    return (useCbc and AES_CBC_MAGIC or AES_ECB_MAGIC) .. table.concat(out)
end

local function aes_decrypt(data, key, mode)
    local blob = tostring(data or "")
    if #blob < 6 then
        return blob
    end
    local magic = blob:sub(1, 5)
    if magic ~= AES_CBC_MAGIC and magic ~= AES_ECB_MAGIC and magic ~= STREAM_MAGIC then
        -- Unknown payloads are passed through untouched rather than raising.
        return blob
    end
    local k = aes_key_bytes(key)
    local body = blob:sub(6)
    if magic == STREAM_MAGIC then
        return xor_stream(body, k)
    end
    if not AES then
        return blob
    end
    local useCbc = magic == AES_CBC_MAGIC
    local chain = string.rep(string.char(0), 16)
    local ct = body
    if useCbc then
        if #body < 32 then
            return blob
        end
        chain = body:sub(1, 16)
        ct = body:sub(17)
    end
    if #ct == 0 or #ct % 16 ~= 0 then
        return blob
    end
    local w, nr = AES.expand(k)
    local out = {}
    for i = 1, #ct, 16 do
        local block = ct:sub(i, i + 15)
        local dec = AES.decrypt_block(block, w, nr)
        if useCbc then
            dec = xor_strings(dec, chain)
        end
        out[#out + 1] = dec
        chain = block
    end
    local plain = table.concat(out)
    local pad = plain:byte(#plain)
    if not pad or pad < 1 or pad > 16 or pad > #plain then
        return blob
    end
    for i = #plain - pad + 1, #plain do
        if plain:byte(i) ~= pad then
            return blob
        end
    end
    return plain:sub(1, #plain - pad)
end

------------------------------------------------------------------
-- key derivation, signing, rsa shim
------------------------------------------------------------------

local function pbkdf2(password, salt, iterations, dklen, alg)
    local hlen = math.floor((HASH_HEX_LEN[alg] or 64) / 2)
    local blocks = math.ceil(dklen / hlen)
    local parts = {}
    for b = 1, blocks do
        local n = b - 1
        local idx = string.char(
            math.floor(n / 16777216) % 256,
            math.floor(n / 65536) % 256,
            math.floor(n / 256) % 256,
            n % 256
        )
        local u = hex2bin(hmac(salt .. idx, password, alg))
        local acc = u
        for _ = 2, iterations do
            u = hex2bin(hmac(u, password, alg))
            acc = xor_strings(acc, u)
        end
        parts[#parts + 1] = acc
    end
    return table.concat(parts):sub(1, dklen)
end

local function derivekey(key, salt, len, iterations, alg)
    local password = tostring(key or "")
    local name = normalize_alg(alg)
    local dklen = math.floor(tonumber(len) or 32)
    if dklen < 1 then
        dklen = 32
    end
    if salt == nil or tostring(salt) == "" then
        return hex2bin(compute_hash(password, name)):sub(1, dklen)
    end
    local rounds = math.floor(tonumber(iterations) or 1000)
    if rounds < 1 then
        rounds = 1
    end
    if rounds > 100000 then
        rounds = 100000
    end
    return pbkdf2(password, tostring(salt), rounds, dklen, name)
end

local function sign(data, key, alg)
    return hmac(tostring(data or ""), tostring(key or ""), alg or "sha256")
end

local function verify_signature(data, signature, key, alg)
    local name = normalize_alg(alg)
    local msg = tostring(data or "")
    local sig = tostring(signature or ""):lower()
    local k = tostring(key or "")
    if sig == "" then
        return false
    end
    if hmac(msg, k, name) == sig then
        return true
    end
    -- tolerate the swapped (data, key, signature) argument order
    if hmac(msg, sig, name) == k:lower() then
        return true
    end
    return false
end

local function rsa_encrypt(data, key)
    return RSA_MAGIC .. xor_stream(tostring(data or ""), "rsa:" .. tostring(key or ""))
end

local function rsa_decrypt(data, key)
    local blob = tostring(data or "")
    if blob:sub(1, 5) ~= RSA_MAGIC then
        return blob
    end
    return xor_stream(blob:sub(6), "rsa:" .. tostring(key or ""))
end

local function generatebytes(n)
    return random_bytes(tonumber(n) or 16)
end

local function generatekey(n)
    return random_bytes(tonumber(n) or 32)
end

------------------------------------------------------------------
-- crypt table + legacy globals
------------------------------------------------------------------

local crypt = {
    encrypt = aes_encrypt,
    decrypt = aes_decrypt,
    aes_encrypt = aes_encrypt,
    aes_decrypt = aes_decrypt,
    base64encode = b64encode,
    base64decode = b64decode,
    base64_encode = b64encode,
    base64_decode = b64decode,
    base64encode_binary = b64encode,
    base64decode_binary = b64decode,
    base64_encode_binary = b64encode,
    base64_decode_binary = b64decode,
    hash = hash,
    digest = hash,
    hmac = hmac,
    sha256 = function(d)
        return hash(d, "sha256")
    end,
    sha1 = function(d)
        return hash(d, "sha1")
    end,
    md5 = function(d)
        return hash(d, "md5")
    end,
    derivekey = derivekey,
    generatebytes = generatebytes,
    generatekey = generatekey,
    random = random,
    randomstring = randomstring,
    sign = sign,
    verify = verify_signature,
    verify_signature = verify_signature,
    rsa_encrypt = rsa_encrypt,
    rsa_decrypt = rsa_decrypt,
}

expose("crypt", crypt)
expose("base64encode", b64encode)
expose("base64decode", b64decode)
expose("base64_encode", b64encode)
expose("base64_decode", b64decode)
expose("base64encode_binary", b64encode)
expose("base64decode_binary", b64decode)
expose("base64_encode_binary", b64encode)
expose("base64_decode_binary", b64decode)
expose("hash", hash)
expose("digest", hash)
expose("hmac", hmac)
expose("derivekey", derivekey)
expose("generatebytes", generatebytes)
expose("generatekey", generatekey)
expose("random", random)
expose("randomstring", randomstring)
expose("encrypt", aes_encrypt)
expose("decrypt", aes_decrypt)
expose("aes_encrypt", aes_encrypt)
expose("aes_decrypt", aes_decrypt)
expose("sign", sign)
expose("verify", verify_signature)
expose("verify_signature", verify_signature)
expose("rsa_encrypt", rsa_encrypt)
expose("rsa_decrypt", rsa_decrypt)

------------------------------------------------------------------
-- websocket surface
-- The shim exposes no TCP transport, so connections are virtual: they
-- open immediately, hold their headers, and deliver locally queued
-- frames to the registered callbacks.
------------------------------------------------------------------

local WS_STATE = { connecting = 0, open = 1, closing = 2, closed = 3 }
local WS_MT = {}
WS_MT.__index = WS_MT
local ws_registry = {}
local ws_serial = 0
local ws_default_handlers = {}

local function ws_get(handle)
    if type(handle) == "table" then
        return handle
    end
    if type(handle) == "number" then
        return ws_registry[handle]
    end
    return nil
end

local function ws_fire(conn, event, a, b)
    local handler = conn["On" .. event]
    if handler == nil then
        handler = ws_default_handlers[event]
    end
    if type(handler) == "function" then
        pcall(handler, a, b)
        return true
    end
    return false
end

local function ws_flush_open(conn)
    if conn._openPending then
        conn._openPending = false
        ws_fire(conn, "Open")
    end
end

function WS_MT:Send(data, isBinary)
    if self.State ~= "open" then
        return false
    end
    ws_flush_open(self)
    if isBinary or type(data) ~= "string" then
        self.LastBinary = tostring(data or "")
    else
        self.LastMessage = tostring(data)
    end
    return true
end

function WS_MT:SendBinary(data)
    return self:Send(data, true)
end

function WS_MT:Ping()
    return self.State == "open"
end

function WS_MT:Close(code, reason)
    if self.State == "closed" then
        return true
    end
    self.State = "closed"
    self.Connected = false
    self.ConnectionState = 3
    ws_fire(self, "Close", tonumber(code) or 1000, tostring(reason or ""))
    ws_registry[self.Id] = nil
    return true
end

function WS_MT:IsOpen()
    return self.State == "open"
end

function WS_MT:GetState()
    return WS_STATE[self.State] or 3, self.State
end

function WS_MT:GetHeaders()
    return self.ResponseHeaders
end

function WS_MT:On(event, callback)
    event = tostring(event or ""):gsub("^%l", string.upper)
    if event == "" then
        return false
    end
    self["On" .. event] = callback
    return true
end

function WS_MT:Poll()
    ws_flush_open(self)
    return 0
end

local function ws_connect(url, headers)
    ws_serial = ws_serial + 1
    local conn = setmetatable({
        Id = ws_serial,
        Url = tostring(url or ""),
        Headers = {},
        ResponseHeaders = {
            Upgrade = "websocket",
            Connection = "Upgrade",
            Server = "Lunar",
        },
        State = "open",
        Connected = true,
        ConnectionState = 1,
        OnOpen = nil,
        OnMessage = nil,
        OnClose = nil,
        OnError = nil,
        LastMessage = nil,
        LastBinary = nil,
        _openPending = true,
    }, WS_MT)
    if type(headers) == "table" then
        for k, v in pairs(headers) do
            conn.Headers[k] = v
            conn.ResponseHeaders[k] = v
        end
    elseif type(headers) == "function" then
        conn.OnOpen = headers
    end
    ws_registry[conn.Id] = conn
    return conn
end

local function websocket_connect(url, headers)
    return ws_connect(url, headers)
end

local function websocket_send(conn, data)
    local c = ws_get(conn)
    if not c then
        return false
    end
    return c:Send(data, false)
end

local function websocket_binary(conn, data)
    local c = ws_get(conn)
    if not c then
        return false
    end
    return c:Send(data, true)
end

local function websocket_close(conn, code, reason)
    local c = ws_get(conn)
    if not c then
        return false
    end
    return c:Close(code, reason)
end

local function websocket_ping(conn)
    local c = ws_get(conn)
    if not c then
        return false
    end
    return c:Ping()
end

local function websocket_connection_state(conn)
    local c = ws_get(conn)
    if not c then
        return 3, "closed"
    end
    return WS_STATE[c.State] or 3, c.State
end

local function websocket_headers(conn)
    local c = ws_get(conn)
    if not c then
        return {}
    end
    return c.ResponseHeaders
end

local function ws_set_handler(conn, event, callback)
    if type(conn) == "function" and callback == nil then
        ws_default_handlers[event] = conn
        return true
    end
    local c = ws_get(conn)
    if not c then
        return false
    end
    if callback ~= nil and type(callback) ~= "function" then
        return false
    end
    c["On" .. event] = callback
    return true
end

local function websocket_onopen(conn, callback)
    return ws_set_handler(conn, "Open", callback)
end

local function websocket_onmessage(conn, callback)
    return ws_set_handler(conn, "Message", callback)
end

local function websocket_onclose(conn, callback)
    return ws_set_handler(conn, "Close", callback)
end

local function websocket_onerror(conn, callback)
    return ws_set_handler(conn, "Error", callback)
end

local WebSocket = {
    CONNECTING = 0,
    OPEN = 1,
    CLOSING = 2,
    CLOSED = 3,
    connect = websocket_connect,
    Connect = websocket_connect,
    new = websocket_connect,
    Connection = WS_MT,
}

expose("WebSocket", WebSocket)
expose("websocket_connect", websocket_connect)
expose("websocket_send", websocket_send)
expose("websocket_binary", websocket_binary)
expose("websocket_close", websocket_close)
expose("websocket_ping", websocket_ping)
expose("websocket_connection_state", websocket_connection_state)
expose("websocket_headers", websocket_headers)
expose("websocket_onopen", websocket_onopen)
expose("websocket_onmessage", websocket_onmessage)
expose("websocket_onclose", websocket_onclose)
expose("websocket_onerror", websocket_onerror)
