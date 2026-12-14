-- forge.json - small JSON encoder/decoder
--   local json = require("forge.json")
--   local text = json.encode({ name = "x", list = {1, 2, 3} })
--   local value = json.decode(text)
-- Empty tables encode as [] unless made with json.object(). json.null stands for JSON null.
local json = {}

json.null = setmetatable({}, { __tostring = function() return "null" end })
local objectMark = {}
function json.object(t) return setmetatable(t or {}, objectMark) end
function json.array(t) t = t or {}; t[0] = nil; return setmetatable(t, { __jsonarray = true }) end

local escapes = { ['"'] = '\\"', ['\\'] = '\\\\', ['\b'] = '\\b', ['\f'] = '\\f', ['\n'] = '\\n', ['\r'] = '\\r', ['\t'] = '\\t' }
local function escapeStr(s)
  return '"' .. s:gsub('[%c"\\]', function(c)
    return escapes[c] or string.format("\\u%04x", c:byte())
  end) .. '"'
end

local function isArray(t)
  local mt = getmetatable(t)
  if mt == objectMark then return false end
  if mt and mt.__jsonarray then return true end
  local n = 0
  for k in pairs(t) do
    if type(k) ~= "number" or k < 1 or math.floor(k) ~= k then return false end
    n = n + 1
  end
  return n == #t
end

local function encode(v, out)
  local t = type(v)
  if v == nil or v == json.null then out[#out + 1] = "null"
  elseif t == "boolean" then out[#out + 1] = tostring(v)
  elseif t == "number" then
    if v ~= v or v == math.huge or v == -math.huge then out[#out + 1] = "null"
    elseif math.type(v) == "integer" then out[#out + 1] = tostring(v)
    else out[#out + 1] = string.format("%.14g", v) end
  elseif t == "string" then out[#out + 1] = escapeStr(v)
  elseif t == "table" then
    if isArray(v) then
      out[#out + 1] = "["
      for i = 1, #v do
        if i > 1 then out[#out + 1] = "," end
        encode(v[i], out)
      end
      out[#out + 1] = "]"
    else
      out[#out + 1] = "{"
      local keys = {}
      for k in pairs(v) do keys[#keys + 1] = tostring(k) end
      table.sort(keys)
      for i, k in ipairs(keys) do
        if i > 1 then out[#out + 1] = "," end
        out[#out + 1] = escapeStr(k)
        out[#out + 1] = ":"
        local val = v[k]
        if val == nil then val = v[tonumber(k)] end
        encode(val, out)
      end
      out[#out + 1] = "}"
    end
  else
    out[#out + 1] = "null"
  end
end

function json.encode(v)
  local out = {}
  encode(v, out)
  return table.concat(out)
end

-- ---------------------------------------------------------------- decode
local function decodeError(str, pos, msg)
  error(string.format("JSON error at %d: %s", pos, msg), 0)
end

local function skip(str, pos)
  return str:find("[^ \t\r\n]", pos) or #str + 1
end

local function utf8char(cp)
  return utf8.char(cp)
end

local parseValue

local function parseString(str, pos)
  local out = {}
  local i = pos + 1
  while true do
    local c = str:sub(i, i)
    if c == "" then decodeError(str, i, "unterminated string") end
    if c == '"' then return table.concat(out), i + 1 end
    if c == "\\" then
      local e = str:sub(i + 1, i + 1)
      local map = { b = "\b", f = "\f", n = "\n", r = "\r", t = "\t", ['"'] = '"', ["\\"] = "\\", ["/"] = "/" }
      if map[e] then out[#out + 1] = map[e]; i = i + 2
      elseif e == "u" then
        local cp = tonumber(str:sub(i + 2, i + 5), 16) or decodeError(str, i, "bad \\u escape")
        i = i + 6
        if cp >= 0xD800 and cp <= 0xDBFF and str:sub(i, i + 1) == "\\u" then
          local lo = tonumber(str:sub(i + 2, i + 5), 16)
          if lo and lo >= 0xDC00 and lo <= 0xDFFF then
            cp = 0x10000 + (cp - 0xD800) * 0x400 + (lo - 0xDC00)
            i = i + 6
          end
        end
        out[#out + 1] = utf8char(cp)
      else decodeError(str, i, "bad escape") end
    else
      local j = str:find('["\\]', i)
      if not j then decodeError(str, i, "unterminated string") end
      out[#out + 1] = str:sub(i, j - 1)
      i = j
    end
  end
end

function parseValue(str, pos)
  pos = skip(str, pos)
  local c = str:sub(pos, pos)
  if c == "{" then
    local obj = json.object({})
    pos = skip(str, pos + 1)
    if str:sub(pos, pos) == "}" then return obj, pos + 1 end
    while true do
      pos = skip(str, pos)
      if str:sub(pos, pos) ~= '"' then decodeError(str, pos, "expected key") end
      local key
      key, pos = parseString(str, pos)
      pos = skip(str, pos)
      if str:sub(pos, pos) ~= ":" then decodeError(str, pos, "expected ':'") end
      local val
      val, pos = parseValue(str, pos + 1)
      obj[key] = val
      pos = skip(str, pos)
      local d = str:sub(pos, pos)
      if d == "}" then return obj, pos + 1 end
      if d ~= "," then decodeError(str, pos, "expected ',' or '}'") end
      pos = pos + 1
    end
  elseif c == "[" then
    local arr = json.array({})
    pos = skip(str, pos + 1)
    if str:sub(pos, pos) == "]" then return arr, pos + 1 end
    while true do
      local val
      val, pos = parseValue(str, pos)
      arr[#arr + 1] = val
      pos = skip(str, pos)
      local d = str:sub(pos, pos)
      if d == "]" then return arr, pos + 1 end
      if d ~= "," then decodeError(str, pos, "expected ',' or ']'") end
      pos = pos + 1
    end
  elseif c == '"' then
    return parseString(str, pos)
  elseif str:sub(pos, pos + 3) == "true" then return true, pos + 4
  elseif str:sub(pos, pos + 4) == "false" then return false, pos + 5
  elseif str:sub(pos, pos + 3) == "null" then return json.null, pos + 4
  else
    local num = str:match("^-?%d+%.?%d*[eE]?[-+]?%d*", pos)
    if not num or num == "" then decodeError(str, pos, "unexpected character '" .. c .. "'") end
    return math.tointeger(tonumber(num)) or tonumber(num), pos + #num
  end
end

function json.decode(str)
  local ok, v, pos = pcall(parseValue, str, 1)
  if not ok then return nil, v end
  return v
end

return json
