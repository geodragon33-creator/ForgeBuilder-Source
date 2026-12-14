-- forge.scene - load and save 3D scenes made in the Forge Builder editor
--
--   local scene = require("forge.scene")
--   local objects = scene.load("scenes/main.scene.lua")   -- builds everything, returns objects by name
--   objects["Helmet"]:rotate(0, 10, 0)
--
-- A scene file is plain Lua that returns a table (easy for people and AIs to edit):
--   return {
--     camera   = { position = {0, 2, 6}, target = {0, 0.5, 0}, fov = 50 },
--     sun      = { direction = {0.4, -1, -0.6}, intensity = 100000, color = "#fff8f0", shadows = true },
--     sky      = "environment",            -- or a colour like "#87b5e8"
--     settings = { shadows = "soft", ssao = true, bloom = 0.05, tonemap = "agx" },
--     objects  = {
--       { name = "Ground", type = "plane", size = {30, 30}, material = { color = "#3a3f47", roughness = 0.9 } },
--       { name = "Crate", type = "box", size = {1, 1, 1}, position = {0, 0.5, 0}, rotation = {0, 45, 0} },
--       { name = "Ball", type = "sphere", radius = 0.5, position = {2, 0.5, 0}, material = { metallic = 1, roughness = 0.2 } },
--       { name = "Pillar", type = "cylinder", radius = 0.3, height = 2, position = {-2, 1, 0} },
--       { name = "Helmet", type = "model", path = "models/DamagedHelmet.glb", position = {0, 1.5, 0}, scale = {0.6, 0.6, 0.6} },
--       { name = "Lamp", type = "light", kind = "point", color = "#ffb060", intensity = 30000, range = 6, position = {1, 2, 0} },
--     },
--   }

local scene = {}
local lastSky = nil

scene.TYPES = { "box", "sphere", "plane", "cylinder", "model", "light" }

local function vec(v, def)
  if type(v) ~= "table" then return { def[1], def[2], def[3] } end
  return { v[1] or def[1], v[2] or def[2], v[3] or def[3] }
end

-- fill in missing fields so every node has a full, predictable shape
function scene.normalize(node)
  node.type = node.type or "box"
  node.name = node.name or node.type
  node.position = vec(node.position, { 0, 0, 0 })
  node.rotation = vec(node.rotation, { 0, 0, 0 })
  node.scale = vec(node.scale, { 1, 1, 1 })
  if node.visible == nil then node.visible = true end
  if node.type == "box" then node.size = vec(node.size, { 1, 1, 1 })
  elseif node.type == "plane" then node.size = { (node.size or {})[1] or 10, (node.size or {})[2] or 10 }
  elseif node.type == "sphere" then node.radius = node.radius or 0.5
  elseif node.type == "cylinder" then node.radius = node.radius or 0.5; node.height = node.height or 1
  elseif node.type == "light" then
    node.kind = node.kind or "point"
    node.color = node.color or "#ffffff"
    node.intensity = node.intensity or 30000
    node.range = node.range or 8
    node.cone = node.cone or 30
    if node.shadows == nil then node.shadows = false end
  end
  if node.type ~= "light" and node.type ~= "model" then
    local m = node.material or {}
    node.material = {
      color = m.color or "#cccccc", metallic = m.metallic or 0, roughness = m.roughness or 0.5,
      emissive = m.emissive, glow = m.glow,
    }
  end
  return node
end

function scene.normalizeDoc(doc)
  doc = doc or {}
  doc.camera = doc.camera or {}
  doc.camera.position = vec(doc.camera.position, { 0, 2, 6 })
  doc.camera.target = vec(doc.camera.target, { 0, 0.5, 0 })
  doc.camera.fov = doc.camera.fov or 50
  if doc.sun ~= false then
    doc.sun = doc.sun or {}
    doc.sun.direction = vec(doc.sun.direction, { 0.4, -1, -0.6 })
    doc.sun.intensity = doc.sun.intensity or 100000
    doc.sun.color = doc.sun.color or "#fff8f0"
    if doc.sun.shadows == nil then doc.sun.shadows = true end
  end
  doc.sky = doc.sky or "environment"
  doc.settings = doc.settings or {}
  local st = doc.settings
  st.antialias = st.antialias or "fxaa"
  st.shadows = st.shadows or "soft"
  if st.ssao == nil then st.ssao = true end
  if st.bloom == nil then st.bloom = 0.05 end
  if st.reflections == nil then st.reflections = false end
  st.tonemap = st.tonemap or "agx"
  st.exposure = st.exposure or 0
  if st.fog == nil then st.fog = false end
  doc.objects = doc.objects or {}
  for _, n in ipairs(doc.objects) do scene.normalize(n) end
  return doc
end

-- read a scene file -> table (nil, error if it cannot be read)
function scene.read(path)
  local src = forge.fs.read(path)
  if not src then return nil, "scene file not found: " .. path end
  local chunk, err = load(src, "@" .. path, "t", {})
  if not chunk then return nil, err end
  local ok, doc = pcall(chunk)
  if not ok then return nil, doc end
  if type(doc) ~= "table" then return nil, "scene file must return a table" end
  return scene.normalizeDoc(doc)
end

-- resolve a model path: relative paths are relative to baseDir (or the project folder)
local function modelPath(path, baseDir)
  if not baseDir or path:match("^%a:[\\/]") or path:match("^[\\/]") then return path end
  return baseDir .. "\\" .. path:gsub("/", "\\")
end

-- create the 3D object for one node
function scene.createObject(node, baseDir)
  local d3 = forge.d3
  local o
  if node.type == "box" then o = d3.box(node.size[1], node.size[2], node.size[3])
  elseif node.type == "sphere" then o = d3.sphere(node.radius)
  elseif node.type == "plane" then o = d3.plane(node.size[1], node.size[2])
  elseif node.type == "cylinder" then o = d3.cylinder(node.radius, node.height)
  elseif node.type == "model" then
    local ok, res = pcall(d3.model, modelPath(node.path or "", baseDir))
    if not ok then forge.log("Scene: " .. tostring(res)); o = d3.box(0.5, 0.5, 0.5); o.missing = true
    else o = res end
  elseif node.type == "light" then
    o = d3.light(node.kind, { color = node.color, intensity = node.intensity, range = node.range,
                              cone = node.cone, shadows = node.shadows })
  else
    o = d3.box(1, 1, 1)
  end
  scene.applyNode(o, node)
  return o
end

-- update an existing object from its node (position, rotation, scale, material, light values)
function scene.applyNode(o, node)
  o:position(node.position[1], node.position[2], node.position[3])
  o:rotation(node.rotation[1], node.rotation[2], node.rotation[3])
  o:scale(node.scale[1], node.scale[2], node.scale[3])
  if node.material and node.type ~= "model" then o:material(node.material)
  elseif node.type == "model" and node.material then o:material(node.material) end
  if node.type == "light" then o:light{ color = node.color, intensity = node.intensity, range = node.range } end
  o:visible(node.visible ~= false)
end

-- apply camera, sun, sky and quality settings
function scene.applyWorld(doc, skipCamera)
  local d3 = forge.d3
  if not skipCamera then d3.camera(doc.camera) end
  if doc.sun then d3.sun(doc.sun) else d3.sun(false) end
  if doc.sky ~= lastSky then d3.sky(doc.sky or "environment"); lastSky = doc.sky end
  d3.settings(doc.settings)
end

-- build a whole scene. Returns objects by name, and the list { {node=, object=}, ... }
function scene.build(doc, baseDir, skipCamera)
  scene.applyWorld(doc, skipCamera)
  local byName, list = {}, {}
  for _, node in ipairs(doc.objects) do
    local o = scene.createObject(node, baseDir)
    byName[node.name] = byName[node.name] or o
    list[#list + 1] = { node = node, object = o }
  end
  return byName, list
end

-- read + build in one go (for games)
function scene.load(path)
  local doc, err = scene.read(path)
  if not doc then error(err, 2) end
  local byName = scene.build(doc)
  return byName, doc
end

-- ---------------------------------------------------------------- saving
local function num(v)
  if math.type(v) == "integer" then return tostring(v) end
  local s = string.format("%.4f", v):gsub("0+$", ""):gsub("%.$", "")
  if s == "-0" then s = "0" end
  return s
end

local function serialize(v, indent)
  indent = indent or ""
  local t = type(v)
  if t == "number" then return num(v)
  elseif t == "boolean" then return tostring(v)
  elseif t == "string" then return string.format("%q", v)
  elseif t ~= "table" then return "nil" end
  -- short arrays of numbers on one line
  local isArray = #v > 0
  local simple = isArray
  for k, x in pairs(v) do
    if type(k) ~= "number" then isArray = false; simple = false end
    if type(x) == "table" then simple = false end
  end
  if simple then
    local parts = {}
    for _, x in ipairs(v) do parts[#parts + 1] = serialize(x) end
    return "{ " .. table.concat(parts, ", ") .. " }"
  end
  local inner = indent .. "  "
  local lines = {}
  if isArray then
    for _, x in ipairs(v) do lines[#lines + 1] = inner .. serialize(x, inner) .. "," end
  else
    -- fixed, readable key order
    local order = { "name", "type", "kind", "path", "size", "radius", "height", "position", "rotation", "scale",
                    "target", "direction", "fov", "color", "intensity", "range", "cone", "shadows", "visible",
                    "material", "metallic", "roughness", "emissive", "glow" }
    local seen, keys = {}, {}
    for _, k in ipairs(order) do if v[k] ~= nil then keys[#keys + 1] = k; seen[k] = true end end
    local rest = {}
    for k in pairs(v) do if not seen[k] then rest[#rest + 1] = k end end
    table.sort(rest, function(a, b) return tostring(a) < tostring(b) end)
    for _, k in ipairs(rest) do keys[#keys + 1] = k end
    for _, k in ipairs(keys) do
      local key = (type(k) == "string" and k:match("^[%a_][%w_]*$")) and k or ("[" .. serialize(k) .. "]")
      lines[#lines + 1] = inner .. key .. " = " .. serialize(v[k], inner) .. ","
    end
  end
  if #lines == 0 then return "{}" end
  return "{\n" .. table.concat(lines, "\n") .. "\n" .. indent .. "}"
end
scene.serialize = serialize

-- scene table -> file text
function scene.toText(doc)
  local clean = { camera = doc.camera, sun = doc.sun, sky = doc.sky, settings = doc.settings, objects = {} }
  for _, n in ipairs(doc.objects) do
    local c = {}
    for k, v in pairs(n) do if type(k) == "string" and k:sub(1, 1) ~= "_" then c[k] = v end end
    if c.visible == true then c.visible = nil end
    clean.objects[#clean.objects + 1] = c
  end
  return "-- Forge Builder scene (edit in the editor or by hand)\nreturn " .. serialize(clean) .. "\n"
end

function scene.save(path, doc)
  return forge.fs.write(path, scene.toText(doc))
end

return scene
