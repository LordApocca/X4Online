local W = {}
X4OnlineWire = W
W.version = 1

local floor, max, min = math.floor, math.max, math.min
local byte, char, sub, format = string.byte, string.char, string.sub, string.format

local ALPHA = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_"
local DIGIT, VALUE = {}, {}
for i = 1, 64 do
  DIGIT[i - 1] = sub(ALPHA, i, i)
  VALUE[byte(ALPHA, i)] = i - 1
end
W.alphabet = ALPHA

function W.uint(n, w)
  local top = 64 ^ w - 1
  n = floor(n + 0.5)
  if n ~= n or n < 0 then n = 0 elseif n > top then n = top end
  local out = {}
  for i = w, 1, -1 do
    out[i] = DIGIT[n % 64]
    n = floor(n / 64)
  end
  return table.concat(out)
end

function W.readUint(s, i, w)
  local n = 0
  for k = i, i + w - 1 do
    local v = VALUE[byte(s, k) or 0]
    if not v then return nil end
    n = n * 64 + v
  end
  return n
end

function W.int(x, w, step)
  return W.uint(x / step + 2 ^ (6 * w - 1), w)
end
function W.readInt(s, i, w, step)
  local n = W.readUint(s, i, w)
  return n and (n - 2 ^ (6 * w - 1)) * step
end

local A12 = 360 / 4096
W.STATE = {
  { "gid", 4, 1, "u" },
  { "x", 5, 0.01, "i" }, { "y", 5, 0.01, "i" }, { "z", 5, 0.01, "i" },
  { "yaw", 2, A12, "a" }, { "pitch", 2, A12, "a" }, { "roll", 2, A12, "a" },
  { "vx", 3, 0.1, "i" }, { "vy", 3, 0.1, "i" }, { "vz", 3, 0.1, "i" },
  { "hull", 2, 0.025, "u" }, { "shield", 2, 0.025, "u" },
  { "flags", 1, 1, "u" },
}
W.FLAG = { travel = 1, boost = 2, docked = 4, parked = 8, destroyed = 16, player = 32 }
W.STATE_LEN = 0
for _, f in ipairs(W.STATE) do W.STATE_LEN = W.STATE_LEN + f[2] end

local function angle(a)
  a = (a or 0) % 360
  return a
end

function W.packShip(r)
  local out = {}
  for k, f in ipairs(W.STATE) do
    local name, w, step, kind = f[1], f[2], f[3], f[4]
    local v = r[name] or 0
    if kind == "a" then
      out[k] = W.uint(floor(angle(v) / step + 0.5) % 4096, w)
    elseif kind == "i" then
      out[k] = W.int(v, w, step)
    else
      out[k] = W.uint(v / step, w)
    end
  end
  return table.concat(out)
end

function W.unpackShip(s, i)
  i = i or 1
  local r = {}
  for _, f in ipairs(W.STATE) do
    local name, w, step, kind = f[1], f[2], f[3], f[4]
    local v
    if kind == "i" then
      v = W.readInt(s, i, w, step)
    else
      v = W.readUint(s, i, w)
      if v and kind == "a" then
        v = v * step
        if v > 180 then v = v - 360 end
      elseif v then
        v = v * step
      end
    end
    if v == nil then return nil end
    r[name] = v
    i = i + w
  end
  return r
end

function W.packState(seq, timeS, groups)
  local out = { W.uint(seq % 16777216, 4), W.uint((timeS or 0) * 1000, 6) }
  for _, g in ipairs(groups) do
    out[#out + 1] = "~" .. g.sector .. "~"
    for _, r in ipairs(g.ships) do
      out[#out + 1] = W.packShip(r)
    end
  end
  return table.concat(out)
end

function W.unpackState(s)
  if #s < 10 then return nil, "too short" end
  local seq, ms = W.readUint(s, 1, 4), W.readUint(s, 5, 6)
  if not seq or not ms then return nil, "bad header" end
  local groups, i = {}, 11
  while i <= #s do
    local a, b, sector = s:find("^~([%w_]+)~", i)
    if not a then return nil, "bad sector at " .. i end
    i = b + 1
    local g = { sector = sector, ships = {} }
    while i <= #s and byte(s, i) ~= 126 do
      if i + W.STATE_LEN - 1 > #s then return nil, "cut record at " .. i end
      local r = W.unpackShip(s, i)
      if not r then return nil, "bad record at " .. i end
      g.ships[#g.ships + 1] = r
      i = i + W.STATE_LEN
    end
    groups[#groups + 1] = g
  end
  return seq, ms / 1000, groups
end

W.null = setmetatable({}, { __tostring = function() return "null" end })
local ARRAY = setmetatable({}, { __mode = "k" })
function W.array(t) t = t or {}; ARRAY[t] = true; return t end

function W.round(x, d)
  local m = 10 ^ (d or 0)
  return floor(x * m + 0.5) / m
end

local ESC = { ['"'] = '\\"', ["\\"] = "\\\\", ["\b"] = "\\b", ["\f"] = "\\f", ["\n"] = "\\n", ["\r"] = "\\r", ["\t"] = "\\t" }
local function str(s)
  return '"' .. s:gsub('[%c"\\]', function(c) return ESC[c] or format("\\u%04x", byte(c)) end) .. '"'
end

local function isArray(t)
  if ARRAY[t] then return true end
  local n = #t
  if n == 0 then return false end
  local k = 0
  for _ in pairs(t) do
    k = k + 1
    if k > n then return false end
  end
  return true
end

local encodeValue
local function num(x)
  if x ~= x or x == math.huge or x == -math.huge then return "null" end
  if x == floor(x) and x >= -2 ^ 53 and x <= 2 ^ 53 then return format("%.0f", x) end
  local s = format("%.14g", x)
  if tonumber(s) ~= x then s = format("%.17g", x) end
  return s
end

encodeValue = function(v, out, depth)
  if depth > 64 then error("nested too deep") end
  local t = type(v)
  if v == nil or v == W.null then
    out[#out + 1] = "null"
  elseif t == "boolean" then
    out[#out + 1] = v and "true" or "false"
  elseif t == "number" then
    out[#out + 1] = num(v)
  elseif t == "string" then
    out[#out + 1] = str(v)
  elseif t == "table" then
    if isArray(v) then
      out[#out + 1] = "["
      for i = 1, #v do
        if i > 1 then out[#out + 1] = "," end
        encodeValue(v[i], out, depth + 1)
      end
      out[#out + 1] = "]"
    else
      local keys = {}
      for k in pairs(v) do keys[#keys + 1] = tostring(k) end
      table.sort(keys)
      out[#out + 1] = "{"
      for i, k in ipairs(keys) do
        if i > 1 then out[#out + 1] = "," end
        out[#out + 1] = str(k)
        out[#out + 1] = ":"
        local val = v[k]
        if val == nil then val = v[tonumber(k)] end
        encodeValue(val, out, depth + 1)
      end
      out[#out + 1] = "}"
    end
  else
    error("can't encode a " .. t)
  end
end

function W.encode(v)
  local out = {}
  local ok, e = pcall(encodeValue, v, out, 0)
  if not ok then return nil, e end
  return table.concat(out)
end

local function utf8(cp)
  if cp < 0x80 then return char(cp) end
  if cp < 0x800 then return char(0xC0 + floor(cp / 64), 0x80 + cp % 64) end
  if cp < 0x10000 then return char(0xE0 + floor(cp / 4096), 0x80 + floor(cp / 64) % 64, 0x80 + cp % 64) end
  return char(0xF0 + floor(cp / 262144), 0x80 + floor(cp / 4096) % 64, 0x80 + floor(cp / 64) % 64, 0x80 + cp % 64)
end

local function decodeAt(s, i, depth)
  if depth > 64 then error("nested too deep") end
  i = s:find("[^ \t\r\n]", i) or #s + 1
  local c = sub(s, i, i)
  if c == "{" then
    local t = {}
    i = s:find("[^ \t\r\n]", i + 1) or #s + 1
    if sub(s, i, i) == "}" then return t, i + 1 end
    while true do
      local k
      k, i = decodeAt(s, i, depth + 1)
      if type(k) ~= "string" then error("key expected at " .. i) end
      i = s:find("[^ \t\r\n]", i) or #s + 1
      if sub(s, i, i) ~= ":" then error("':' expected at " .. i) end
      local v
      v, i = decodeAt(s, i + 1, depth + 1)
      if v ~= W.null then t[k] = v end
      i = s:find("[^ \t\r\n]", i) or #s + 1
      c = sub(s, i, i)
      if c == "}" then return t, i + 1 end
      if c ~= "," then error("',' or '}' expected at " .. i) end
      i = i + 1
    end
  elseif c == "[" then
    local t = W.array({})
    i = s:find("[^ \t\r\n]", i + 1) or #s + 1
    if sub(s, i, i) == "]" then return t, i + 1 end
    while true do
      local v
      v, i = decodeAt(s, i, depth + 1)
      t[#t + 1] = v
      i = s:find("[^ \t\r\n]", i) or #s + 1
      c = sub(s, i, i)
      if c == "]" then return t, i + 1 end
      if c ~= "," then error("',' or ']' expected at " .. i) end
      i = i + 1
    end
  elseif c == '"' then
    local out, j = {}, i + 1
    while true do
      local a = s:find('["\\]', j)
      if not a then error("unterminated string") end
      out[#out + 1] = sub(s, j, a - 1)
      if sub(s, a, a) == '"' then return table.concat(out), a + 1 end
      local e = sub(s, a + 1, a + 1)
      if e == "u" then
        local cp = tonumber(sub(s, a + 2, a + 5), 16)
        if not cp then error("bad \\u at " .. a) end
        j = a + 6
        if cp >= 0xD800 and cp < 0xDC00 and sub(s, j, j + 1) == "\\u" then
          local lo = tonumber(sub(s, j + 2, j + 5), 16)
          if lo and lo >= 0xDC00 and lo < 0xE000 then
            cp = 0x10000 + (cp - 0xD800) * 1024 + (lo - 0xDC00)
            j = j + 6
          end
        end
        out[#out + 1] = utf8(cp)
      else
        local m = ({ b = "\b", f = "\f", n = "\n", r = "\r", t = "\t", ['"'] = '"', ["\\"] = "\\", ["/"] = "/" })[e]
        if not m then error("bad escape at " .. a) end
        out[#out + 1] = m
        j = a + 2
      end
    end
  elseif s:find("^true", i) then return true, i + 4
  elseif s:find("^false", i) then return false, i + 5
  elseif s:find("^null", i) then return W.null, i + 4
  else
    local a, b = s:find("^-?%d+%.?%d*[eE]?[-+]?%d*", i)
    if not a then error("unexpected '" .. c .. "' at " .. i) end
    local n = tonumber(sub(s, a, b))
    if not n then error("bad number at " .. i) end
    return n, b + 1
  end
end

function W.decode(s)
  if type(s) ~= "string" then return nil, "not text" end
  local ok, v, i = pcall(decodeAt, s, 1, 0)
  if not ok then return nil, tostring(v) end
  if s:find("[^ \t\r\n]", i) then return nil, "extra text at " .. i end
  return v
end

function W.fromMD(v, depth)
  depth = depth or 0
  local t = type(v)
  if t == "table" then
    if depth > 32 then return nil end
    local arr = #v > 0
    local out = arr and W.array({}) or {}
    for k, x in pairs(v) do
      local key = type(k) == "string" and k:gsub("^%$", "") or k
      out[key] = W.fromMD(x, depth + 1)
    end
    return out
  elseif t == "number" or t == "string" or t == "boolean" then
    return v
  elseif v == nil then
    return nil
  end
  return "?" .. t .. ":" .. tostring(v)
end

function W.toMD(v, prefix)
  if type(v) ~= "table" or v == W.null then
    if v == W.null then return nil end
    return v
  end
  prefix = prefix or ""
  local out = {}
  if isArray(v) then
    for i = 1, #v do out[i] = W.toMD(v[i], prefix) end
  else
    for k, x in pairs(v) do out[prefix .. tostring(k)] = W.toMD(x, prefix) end
  end
  return out
end

return W
