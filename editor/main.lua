-- Forge Editor - visual 3D scene editor for Forge Builder
-- Right-drag: orbit   Middle-drag (or Shift+right-drag): pan   Wheel: zoom   F: focus selection
-- Left-click: select   Drag arrows: move   Ctrl+Z / Ctrl+Y: undo / redo   Ctrl+S: save
-- Ctrl+D: duplicate   Delete: remove
local ui = require("forge.ui")
local scene = require("forge.scene")
local Script = require("script_editor")
local T = ui.theme
local g, d3 = forge.gfx, forge.d3

local P = forge.sys.paths()
local args = forge.sys.args()
local projectDir = args[1] or (P.projects .. "\\Test3D")
local scriptOnly = args[2]=="--scripts"
local scenePath = (not scriptOnly and args[2]) or (projectDir .. "\\scenes\\main.scene.lua")
local tab = scriptOnly and "script" or "scene"
local script = Script.new(projectDir)
local playJob
-- Forge Hub writes this file to make an already-open editor jump to an error line
local gotoFile = projectDir .. "\\.forge\\editor-goto.txt"
local gotoTimer = 0

local doc                       -- the scene being edited
local items = {}                -- items[i] = 3D object for doc.objects[i]
local sel = nil                 -- index into doc.objects, or "world" / "camera"
local view = { yaw = 35, pitch = 22, dist = 9, target = { 0, 0.5, 0 } }
local dirty = false
local status = ""
local undoStack, redoStack = {}, {}
local lastText = nil            -- scene text before the current change
local changeOpen = false
local drag = nil                -- handle being dragged (gizmo or sun)
local lastMX, lastMY = 0, 0
local pendingDialog = nil       -- { id = , kind = }
local ins = {}                  -- inspector edit buffers (hex colour text etc.)
local outline = { pick = 1 }
local VP = { x = 0, y = 0, w = 1, h = 1 }

local LEFT_W, RIGHT_W, TOP_H, BOTTOM_H, TAB_H = 250, 320, 94, 26, 42
local lastTitle = nil
local W = {}                    -- persistent holders for inspector widgets that edit derived values

-- ---------------------------------------------------------------- helpers
local function join(a, b) return (a:gsub("[\\/]+$", "")) .. "\\" .. b end
local function baseName(p) return p:match("([^\\/]+)$") or p end
local function clamp(v, a, b) return math.max(a, math.min(b, v)) end

local function setStatus(s) status = s; forge.log(s) end

local function defaultDoc()
  return scene.normalizeDoc({
    objects = {
      { name = "Ground", type = "plane", size = { 30, 30 }, material = { color = "#3a3f47", roughness = 0.9 } },
      { name = "Box", type = "box", position = { 0, 0.5, 0 }, material = { color = "#e07a20", roughness = 0.4 } },
    },
  })
end

local function docText() return scene.toText(doc) end

local function textToDoc(text)
  local chunk = load(text, "scene", "t", {})
  return scene.normalizeDoc(chunk())
end

-- ---------------------------------------------------------------- building
local function clearObjects()
  for _, o in pairs(items) do o:remove() end
  items = {}
end

local function rebuild()
  clearObjects()
  scene.applyWorld(doc, true)
  for i, node in ipairs(doc.objects) do items[i] = scene.createObject(node, projectDir) end
end

local function recreate(i)
  if items[i] then items[i]:remove() end
  items[i] = scene.createObject(doc.objects[i], projectDir)
end

local function markChanged()
  dirty = true
  if not changeOpen then
    if lastText then
      undoStack[#undoStack + 1] = lastText
      if #undoStack > 100 then table.remove(undoStack, 1) end
    end
    redoStack = {}
    changeOpen = true
  end
end

local function closeChange()
  if changeOpen and not forge.input.isMouseDown(1) and not ui.typing() then
    lastText = docText()
    changeOpen = false
  end
end

local function restore(text)
  doc = textToDoc(text)
  if type(sel) == "number" and sel > #doc.objects then sel = nil end
  rebuild()
  dirty = true
  lastText = text
end

local function undo()
  if #undoStack == 0 then return end
  redoStack[#redoStack + 1] = docText()
  restore(table.remove(undoStack))
  setStatus("Undo")
end

local function redo()
  if #redoStack == 0 then return end
  undoStack[#undoStack + 1] = docText()
  restore(table.remove(redoStack))
  setStatus("Redo")
end

-- ---------------------------------------------------------------- files
local function openScene(path)
  if not path:lower():match("%.lua$") then
    setStatus("Not a scene file (scenes end in .scene.lua): " .. path)
    if doc then return end
    path = projectDir .. "\\scenes\\main.scene.lua"
  end
  local d, err
  if forge.fs.exists(path) then d, err = scene.read(path) end
  if not d then
    if err then setStatus("Could not open scene: " .. err) end
    d = defaultDoc()
  end
  doc = d
  scenePath = path
  sel = nil
  undoStack, redoStack = {}, {}
  rebuild()
  lastText = docText()
  dirty = false
  local c = doc.camera
  view.target = { c.target[1], c.target[2], c.target[3] }
  setStatus("Opened " .. path)
end

local function saveScene(path)
  path = path or scenePath
  forge.fs.mkdir(path:match("^(.*)[\\/]") or ".")
  if scene.save(path, doc) then
    scenePath = path
    dirty = false
    setStatus("Saved " .. path)
  else
    setStatus("Could not save " .. path)
  end
end

-- ---------------------------------------------------------------- objects
local function uniqueName(base)
  local used = {}
  for _, n in ipairs(doc.objects) do used[n.name] = true end
  if not used[base] then return base end
  local i = 2
  while used[base .. " " .. i] do i = i + 1 end
  return base .. " " .. i
end

local function addNode(node)
  markChanged()
  node.name = uniqueName(node.name or node.type)
  scene.normalize(node)
  doc.objects[#doc.objects + 1] = node
  local i = #doc.objects
  items[i] = scene.createObject(node, projectDir)
  sel = i
  setStatus("Added " .. node.name)
end

local function addShape(kind)
  local t = view.target
  local node = { type = kind, name = kind:sub(1, 1):upper() .. kind:sub(2) }
  if kind == "plane" then node.position = { t[1], 0, t[3] }; node.size = { 4, 4 }
  else node.position = { t[1], 0.5, t[3] } end
  addNode(node)
end

local function addLight(kind)
  local t = view.target
  addNode({ type = "light", kind = kind, name = kind == "spot" and "Spot light" or "Light",
            position = { t[1], 2.5, t[3] }, color = "#ffd7a8", intensity = 40000, range = 8 })
end

local function deepCopy(v)
  if type(v) ~= "table" then return v end
  local c = {}
  for k, x in pairs(v) do c[k] = deepCopy(x) end
  return c
end

local function duplicate()
  if type(sel) ~= "number" then return end
  local node = deepCopy(doc.objects[sel])
  node.position[1] = node.position[1] + 1
  addNode(node)
end

local function deleteSelected()
  if type(sel) ~= "number" then return end
  markChanged()
  local name = doc.objects[sel].name
  items[sel]:remove()
  table.remove(items, sel)
  table.remove(doc.objects, sel)
  sel = nil
  setStatus("Deleted " .. name)
end

local function relativeToProject(path)
  local pd = projectDir:lower():gsub("/", "\\"):gsub("\\$", "") .. "\\"
  local lp = path:lower():gsub("/", "\\")
  if lp:sub(1, #pd) == pd then return (path:sub(#pd + 1):gsub("\\", "/")) end
  return nil
end

local function importModel(path)
  local rel = relativeToProject(path)
  if not rel then
    -- copy the model into the project so the project stays self-contained
    local data = forge.fs.read(path)
    if not data then setStatus("Could not read " .. path); return end
    local dest = join(join(projectDir, "models"), baseName(path))
    forge.fs.mkdir(join(projectDir, "models"))
    forge.fs.write(dest, data)
    rel = "models/" .. baseName(path)
    if path:lower():match("%.gltf$") then setStatus("Copied " .. baseName(path) .. " - copy its .bin/textures into models too") end
  end
  local t = view.target
  addNode({ type = "model", name = (baseName(path):gsub("%.%w+$", "")), path = rel, position = { t[1], 0, t[3] } })
end

-- ---------------------------------------------------------------- math for gizmos
local rad = math.rad
local function xform(node, p)
  local x, y, z = p[1] * node.scale[1], p[2] * node.scale[2], p[3] * node.scale[3]
  local rx, ry, rz = rad(node.rotation[1]), rad(node.rotation[2]), rad(node.rotation[3])
  x, y = x * math.cos(rz) - y * math.sin(rz), x * math.sin(rz) + y * math.cos(rz)
  y, z = y * math.cos(rx) - z * math.sin(rx), y * math.sin(rx) + z * math.cos(rx)
  x, z = x * math.cos(ry) + z * math.sin(ry), -x * math.sin(ry) + z * math.cos(ry)
  return { x + node.position[1], y + node.position[2], z + node.position[3] }
end

local function project(p) return d3.project(p[1], p[2], p[3]) end

local function segDist(px, py, ax, ay, bx, by)
  local dx, dy = bx - ax, by - ay
  local len2 = dx * dx + dy * dy
  local t = len2 > 0 and clamp(((px - ax) * dx + (py - ay) * dy) / len2, 0, 1) or 0
  local cx, cy = ax + t * dx, ay + t * dy
  return math.sqrt((px - cx) ^ 2 + (py - cy) ^ 2)
end

local AXES = {
  { dir = { 1, 0, 0 }, color = "#e8504f" },
  { dir = { 0, 1, 0 }, color = "#6cc24a" },
  { dir = { 0, 0, 1 }, color = "#4a8fe8" },
}
local mode = "move"            -- gizmo mode: "move", "rotate" or "scale"

local function gizmoAllowed(node)
  if node.type == "light" then
    if mode == "scale" then return false end
    if mode == "rotate" and node.kind ~= "spot" then return false end
  end
  return true
end

-- screen-space handles for the selected object
local function buildGizmo(node)
  if not gizmoAllowed(node) then return nil end
  local p = node.position
  local ox, oy, front = project(p)
  if not front then return nil end
  local len = view.dist * 0.16
  local gz = { ox = ox, oy = oy, len = len, handles = {} }
  if mode == "rotate" then
    for i = 1, 3 do
      local pts = {}
      for k = 0, 48 do
        local a = k / 48 * math.pi * 2
        local c, sn = math.cos(a) * len, math.sin(a) * len
        local q
        if i == 1 then q = { p[1], p[2] + c, p[3] + sn }
        elseif i == 2 then q = { p[1] + c, p[2], p[3] + sn }
        else q = { p[1] + c, p[2] + sn, p[3] } end
        local sx, sy, f = project(q)
        pts[#pts + 1] = { sx, sy, f }
      end
      gz.handles[#gz.handles + 1] = { kind = "ring", axis = i, pts = pts }
    end
  else
    for i, a in ipairs(AXES) do
      local ex, ey = project({ p[1] + a.dir[1] * len, p[2] + a.dir[2] * len, p[3] + a.dir[3] * len })
      gz.handles[#gz.handles + 1] = { kind = "axis", axis = i, ex = ex, ey = ey }
    end
    gz.handles[#gz.handles + 1] = { kind = "center" }
  end
  return gz
end

local function handleDist(gz, h, mx, my)
  if h.kind == "axis" then return segDist(mx, my, gz.ox, gz.oy, h.ex, h.ey)
  elseif h.kind == "center" then return math.max(math.abs(mx - gz.ox), math.abs(my - gz.oy)) - 7
  end
  local best = 1e9
  for k = 1, #h.pts - 1 do
    local a, b = h.pts[k], h.pts[k + 1]
    if a[3] and b[3] then best = math.min(best, segDist(mx, my, a[1], a[2], b[1], b[2])) end
  end
  return best
end

local function hotHandle(gz, mx, my)
  if not gz then return nil end
  local best, bd = nil, 8
  for _, h in ipairs(gz.handles) do
    local d = handleDist(gz, h, mx, my)
    if d < bd then best, bd = h, d end
  end
  return best
end

local function rayToGround(mx, my, height)
  local ox, oy, oz, dx, dy, dz = d3.ray(mx, my)
  if math.abs(dy) < 1e-6 then return nil end
  local t = (height - oy) / dy
  if t <= 0 then return nil end
  return ox + dx * t, oz + dz * t
end

-- sun handle: a little sun floating above the view target, with an arrow showing the light direction
local function sunHandle()
  if not doc.sun then return nil end
  local d = doc.sun.direction
  local l = math.sqrt(d[1] ^ 2 + d[2] ^ 2 + d[3] ^ 2)
  if l < 1e-6 then return nil end
  local n = { d[1] / l, d[2] / l, d[3] / l }
  local t, r = view.target, view.dist * 0.45
  local sp = { t[1] - n[1] * r, t[2] - n[2] * r, t[3] - n[3] * r }
  local sx, sy, f = project(sp)
  local ex, ey, f2 = project({ sp[1] + n[1] * r * 0.4, sp[2] + n[2] * r * 0.4, sp[3] + n[3] * r * 0.4 })
  if not f then return nil end
  return { sx = sx, sy = sy, ex = ex, ey = ey, f2 = f2, n = n }
end

local function copy3(v) return { v[1], v[2], v[3] } end
-- ---------------------------------------------------------------- camera
local function applyView()
  local cp, sp = math.cos(rad(view.pitch)), math.sin(rad(view.pitch))
  local cy, sy = math.cos(rad(view.yaw)), math.sin(rad(view.yaw))
  local t = view.target
  local eye = { t[1] + view.dist * cp * sy, t[2] + view.dist * sp, t[3] + view.dist * cp * cy }
  view.eye = eye
  d3.camera{ position = eye, target = t, fov = 50, near = 0.05, far = 5000 }
end

local function focusSelected()
  if type(sel) ~= "number" then return end
  local o, node = items[sel], doc.objects[sel]
  local x1, y1, z1, x2, y2, z2 = o:bounds()
  local c = xform(node, { (x1 + x2) / 2, (y1 + y2) / 2, (z1 + z2) / 2 })
  local size = math.max((x2 - x1) * node.scale[1], (y2 - y1) * node.scale[2], (z2 - z1) * node.scale[3], 0.5)
  view.target = c
  view.dist = clamp(size * 2.5, 1.5, 500)
end
-- ---------------------------------------------------------------- viewport input
local function viewportInput()
  local mx, my = forge.input.mouse()
  local dx, dy = mx - lastMX, my - lastMY
  lastMX, lastMY = mx, my
  local over = ui.hover(VP.x, VP.y, VP.w, VP.h)

  -- orbit / pan / zoom
  local right, middle = forge.input.isMouseDown(3), forge.input.isMouseDown(2)
  if (forge.input.mousePressed(3) or forge.input.mousePressed(2)) and over then view.dragging = true end
  if not right and not middle then view.dragging = false end
  if view.dragging then
    if middle or (right and forge.input.shift()) then
      local cy, sy = math.cos(rad(view.yaw)), math.sin(rad(view.yaw))
      local s = view.dist * 0.0016
      local t = view.target
      t[1] = t[1] - (cy * dx) * s
      t[3] = t[3] + (sy * dx) * s
      t[2] = t[2] + dy * s
    else
      view.yaw = view.yaw - dx * 0.3
      view.pitch = clamp(view.pitch + dy * 0.3, -89, 89)
    end
  end
  local _, wy = forge.input.wheel()
  if over and wy ~= 0 then view.dist = clamp(view.dist * (0.88 ^ wy), 0.5, 2000) end

  -- dragging the sun
  if drag and drag.sun then
    if not forge.input.isMouseDown(1) then drag = nil; return end
    drag.az = drag.az - dx * 0.4
    drag.el = clamp(drag.el + dy * 0.3, 3, 90)
    local az, el = math.rad(drag.az), math.rad(drag.el)
    doc.sun.direction = { math.sin(az) * math.cos(el), -math.sin(el), math.cos(az) * math.cos(el) }
    markChanged()
    d3.sun(doc.sun)
    return
  end

  -- gizmo drag in progress
  if drag then
    if not forge.input.isMouseDown(1) then drag = nil; return end
    local node = doc.objects[sel]
    if not node then drag = nil; return end
    local h = drag.h
    local snap = forge.input.ctrl()
    local axisDelta = 0
    if h.kind == "axis" then
      axisDelta = ((mx - drag.mx) * drag.u[1] + (my - drag.my) * drag.u[2]) / drag.ppu
    end
    if mode == "move" then
      if h.kind == "axis" then
        local v = drag.pos[h.axis] + axisDelta
        if snap then v = math.floor(v * 2 + 0.5) / 2 end
        node.position[h.axis] = v
      else
        local hx, hz = rayToGround(mx, my, drag.pos[2])
        if hx then
          local nx, nz = hx - drag.off[1], hz - drag.off[2]
          if snap then nx, nz = math.floor(nx * 2 + 0.5) / 2, math.floor(nz * 2 + 0.5) / 2 end
          node.position[1], node.position[3] = nx, nz
        end
      end
    elseif mode == "scale" then
      if h.kind == "axis" then
        local v = math.max(0.01, drag.scl[h.axis] * (1 + axisDelta / drag.len))
        if snap then v = math.max(0.1, math.floor(v * 10 + 0.5) / 10) end
        node.scale[h.axis] = v
      else
        local f = math.max(0.01, 1 + ((mx - drag.mx) - (my - drag.my)) / 150)
        for i = 1, 3 do
          local v = math.max(0.01, drag.scl[i] * f)
          if snap then v = math.max(0.1, math.floor(v * 10 + 0.5) / 10) end
          node.scale[i] = v
        end
      end
    elseif mode == "rotate" and h.kind == "ring" then
      local a = math.atan(my - drag.oy, mx - drag.ox)
      local d = math.deg(a - drag.a0)
      d = (d + 180) % 360 - 180
      drag.acc = drag.acc + d
      drag.a0 = a
      local v = drag.rot[h.axis] - drag.acc * drag.sign
      if snap then v = math.floor(v / 15 + 0.5) * 15 end
      node.rotation[h.axis] = v
    end
    markChanged()
    scene.applyNode(items[sel], node)
    return
  end

  if not (over and forge.input.mousePressed(1)) then return end
  -- grab a gizmo handle?
  if type(sel) == "number" and doc.objects[sel] then
    local node = doc.objects[sel]
    local gz = buildGizmo(node)
    local h = hotHandle(gz, mx, my)
    if h then
      drag = { h = h, mx = mx, my = my, ox = gz.ox, oy = gz.oy, len = gz.len,
               pos = copy3(node.position), rot = copy3(node.rotation), scl = copy3(node.scale) }
      if h.kind == "axis" then
        local ex, ey = h.ex - gz.ox, h.ey - gz.oy
        local l = math.sqrt(ex * ex + ey * ey)
        if l < 4 then drag = nil; return end
        drag.u = { ex / l, ey / l }
        drag.ppu = l / gz.len
      elseif h.kind == "center" and mode == "move" then
        local hx, hz = rayToGround(mx, my, node.position[2])
        if not hx then drag = nil; return end
        drag.off = { hx - node.position[1], hz - node.position[3] }
      elseif h.kind == "ring" then
        drag.a0 = math.atan(my - gz.oy, mx - gz.ox)
        drag.acc = 0
        local e = view.eye
        local a = AXES[h.axis].dir
        local toEye = { e[1] - node.position[1], e[2] - node.position[2], e[3] - node.position[3] }
        drag.sign = (a[1] * toEye[1] + a[2] * toEye[2] + a[3] * toEye[3]) >= 0 and 1 or -1
      end
      return
    end
  end
  -- grab the sun?
  local sh = sunHandle()
  if sh and math.abs(mx - sh.sx) < 14 and math.abs(my - sh.sy) < 14 then
    local n = sh.n
    drag = { sun = true, el = math.deg(math.asin(clamp(-n[2], -1, 1))), az = math.deg(math.atan(n[1], n[3])) }
    sel = "world"
    return
  end
  -- otherwise select what is under the mouse
  local hit = d3.pick(mx, my)
  sel = nil
  if hit then
    for i, o in ipairs(items) do if o == hit then sel = i end end
  end
end

-- ---------------------------------------------------------------- viewport drawing (overlay)
local EDGES = { {1,2},{2,4},{4,3},{3,1},{5,6},{6,8},{8,7},{7,5},{1,5},{2,6},{3,7},{4,8} }

local function drawSelection()
  if type(sel) ~= "number" or not items[sel] then return end
  local node, o = doc.objects[sel], items[sel]
  local x1, y1, z1, x2, y2, z2 = o:bounds()
  local pts = {}
  local k = 1
  for _, x in ipairs({ x1, x2 }) do for _, y in ipairs({ y1, y2 }) do for _, z in ipairs({ z1, z2 }) do
    local sx, sy, f = project(xform(node, { x, y, z }))
    pts[k] = { sx, sy, f }; k = k + 1
  end end end
  g.color(T.accent)
  for _, e in ipairs(EDGES) do
    local a, b = pts[e[1]], pts[e[2]]
    if a[3] and b[3] then g.line(a[1], a[2], b[1], b[2], 1.5) end
  end
  -- gizmo
  local gz = buildGizmo(node)
  if not gz then return end
  local mx, my = forge.input.mouse()
  local hot = drag and drag.h or (not drag and hotHandle(gz, mx, my))
  for _, h in ipairs(gz.handles) do
    local isHot = hot and (hot == h or (hot.kind == h.kind and hot.axis == h.axis))
    if h.kind == "ring" then
      g.color(isHot and "#ffffff" or AXES[h.axis].color)
      for k = 1, #h.pts - 1 do
        local a, b = h.pts[k], h.pts[k + 1]
        if a[3] and b[3] then g.line(a[1], a[2], b[1], b[2], isHot and 3.5 or 2.5) end
      end
    elseif h.kind == "axis" then
      g.color(isHot and "#ffffff" or AXES[h.axis].color)
      g.line(gz.ox, gz.oy, h.ex, h.ey, isHot and 4 or 3)
      if mode == "scale" then g.rect("fill", h.ex - 6, h.ey - 6, 12, 12, 2)
      else g.circle("fill", h.ex, h.ey, isHot and 7 or 6) end
    end
  end
  local centerHot = hot and hot.kind == "center"
  g.color(centerHot and "#ffffff" or "#dcdfe6")
  if mode == "rotate" then g.circle("fill", gz.ox, gz.oy, 4)
  else g.rect(centerHot and "fill" or "line", gz.ox - 6, gz.oy - 6, 12, 12, 2) end
end

local function drawSun()
  local sh = sunHandle()
  if not sh then return end
  local mx, my = forge.input.mouse()
  local hot = (drag and drag.sun) or (not drag and math.abs(mx - sh.sx) < 14 and math.abs(my - sh.sy) < 14)
  if sh.f2 then
    g.color(1, 0.85, 0.3, 0.8)
    g.line(sh.sx, sh.sy, sh.ex, sh.ey, 2)
    g.circle("fill", sh.ex, sh.ey, 3)
  end
  g.color(hot and "#ffffff" or "#ffd34d")
  for k = 0, 7 do
    local a = k / 8 * math.pi * 2
    g.line(sh.sx + math.cos(a) * 13, sh.sy + math.sin(a) * 13, sh.sx + math.cos(a) * 18, sh.sy + math.sin(a) * 18, 2)
  end
  g.circle("fill", sh.sx, sh.sy, 9)
  if hot then
    g.color(0, 0, 0, 0.6); g.rect("fill", sh.sx + 22, sh.sy - 11, 150, 22, 5)
    g.color("#ffffff"); g.text("Sun - drag to aim", sh.sx + 30, sh.sy - 9, 13)
  end
end

local function drawLightIcons()
  for i, node in ipairs(doc.objects) do
    if node.type == "light" then
      local sx, sy, f = project(node.position)
      if f then
        g.color(0, 0, 0, 0.5); g.circle("fill", sx, sy, 11)
        g.color(node.color or "#ffffff"); g.circle("fill", sx, sy, 6)
        g.color(1, 1, 1, sel == i and 1 or 0.6); g.circle("line", sx, sy, 11)
        if node.shadows then   -- casts shadows: extra orange ring
          g.color(T.accent); g.circle("line", sx, sy, 15); g.circle("line", sx, sy, 15.5)
        end
      end
    end
  end
end

-- ---------------------------------------------------------------- inspector widgets
local PALETTE = { "#f2f2f2", "#8a8f99", "#2b2e35", "#e07a20", "#e0564f", "#59c27a", "#4a8fe8", "#c9a227", "#7b4fd0", "#6b4a32" }

local function sectionTitle(L, text)
  L:space(4)
  local r = L:next(20)
  ui.label(text, r, { size = 12, color = T.dim })
end

local function vec3Row(L, label, v, step, onChange)
  local r = L:next(16)
  ui.label(label, r, { size = 12, color = T.dim })
  local a, b, c = L:row(3, 28, 6)
  local changed = false
  local names = { "X", "Y", "Z" }
  for i, rect in ipairs({ a, b, c }) do
    if ui.number(v, i, rect, { step = step, format = "%.2f", label = names[i], id = label .. names[i] .. tostring(v) }) then changed = true end
  end
  if changed then onChange() end
end

-- colour: hex text box + palette swatches; returns true if t[key] changed
local function colorField(L, label, t, key, uid)
  local r = L:next(16)
  ui.label(label, r, { size = 12, color = T.dim })
  local bufKey = uid or (tostring(t) .. key)
  if ins[bufKey] == nil or not ui.typing() then ins[bufKey] = { v = t[key] or "#ffffff" } end
  local row = L:next(30)
  local x, y, w = row[1], row[2], row[3]
  g.color(t[key] or "#ffffff"); g.rect("fill", x, y, 30, 30, 6)
  local changed = false
  ui.textbox(ins[bufKey], "v", { x + 38, y, w - 38, 30 }, { maxLength = 9 })
  local v = ins[bufKey].v
  if v:match("^#%x%x%x%x%x%x$") and v ~= t[key] then t[key] = v; changed = true end
  local sw = L:next(20)
  local n = #PALETTE
  local cw = (sw[3] - (n - 1) * 4) / n
  for i, c in ipairs(PALETTE) do
    local cx = sw[1] + (i - 1) * (cw + 4)
    g.color(c); g.rect("fill", cx, sw[2], cw, 20, 4)
    if ui.button("", cx, sw[2], cw, 20, { style = "ghost", id = bufKey .. "sw" .. i, tooltip = c }) then
      t[key] = c; ins[bufKey].v = c; changed = true
    end
  end
  return changed
end

local function sliderRow(L, label, t, key, min, max, opts)
  local r = L:next(16)
  ui.label(label, r, { size = 12, color = T.dim })
  return ui.slider(t, key, min, max, L:next(24), opts)
end

-- ---------------------------------------------------------------- inspector
local function inspectObject(L, i)
  local node = doc.objects[i]
  local o = items[i]
  local apply, rebuildIt = false, false

  local r = L:next(16); ui.label("Name", r, { size = 12, color = T.dim })
  if ui.textbox(node, "name", L:next(32)) then apply = true end
  ui.label(node.type:upper() .. (node.type == "light" and (" - " .. node.kind) or ""), L:next(18), { size = 12, color = T.accent })

  vec3Row(L, "Position", node.position, 0.1, function() apply = true end)
  vec3Row(L, "Rotation", node.rotation, 5, function() apply = true end)
  if node.type ~= "light" then vec3Row(L, "Scale", node.scale, 0.1, function() apply = true end) end

  if node.type == "box" then
    vec3Row(L, "Size", node.size, 0.1, function() rebuildIt = true end)
  elseif node.type == "plane" then
    local a, b = L:row(2, 28, 6)
    if ui.number(node.size, 1, a, { step = 0.5, min = 0.1, label = "W" }) then rebuildIt = true end
    if ui.number(node.size, 2, b, { step = 0.5, min = 0.1, label = "D" }) then rebuildIt = true end
  elseif node.type == "sphere" then
    if sliderRow(L, "Radius", node, "radius", 0.05, 10, { step = 0.05 }) then rebuildIt = true end
  elseif node.type == "cylinder" then
    if sliderRow(L, "Radius", node, "radius", 0.05, 10, { step = 0.05 }) then rebuildIt = true end
    if sliderRow(L, "Height", node, "height", 0.05, 20, { step = 0.05 }) then rebuildIt = true end
  elseif node.type == "model" then
    sectionTitle(L, "MODEL FILE")
    ui.label(node.path or "-", L:next(22), { size = 13 })
    if o and o.missing then ui.label("File not found - showing a box", L:next(18), { size = 12, color = T.danger }) end
    if ui.button("Change model...", L:next(30)) then
      pendingDialog = { id = forge.sys.openFile({ { name = "glTF models", pattern = "glb;gltf" } }, projectDir), kind = "replaceModel", index = i }
    end
  end

  if node.type == "light" then
    sectionTitle(L, "LIGHT")
    if colorField(L, "Colour", node, "color") then apply = true end
    if sliderRow(L, "Intensity", node, "intensity", 0, 300000, { step = 1000, format = "%.0f" }) then apply = true end
    if sliderRow(L, "Range (m)", node, "range", 0.5, 60, { step = 0.5 }) then apply = true end
    if node.kind == "spot" then
      if sliderRow(L, "Cone (degrees)", node, "cone", 5, 85, { step = 1, format = "%.0f" }) then rebuildIt = true end
    end
    if ui.toggle(node, "shadows", "Casts shadows", L:next(28)) then rebuildIt = true end
  elseif node.type ~= "model" then
    sectionTitle(L, "MATERIAL")
    local m = node.material
    if colorField(L, "Colour", m, "color") then apply = true end
    if sliderRow(L, "Metallic", m, "metallic", 0, 1) then apply = true end
    if sliderRow(L, "Roughness", m, "roughness", 0, 1) then apply = true end
    W.glow = W.glow or {}
    W.glow.on = m.emissive ~= nil
    if ui.toggle(W.glow, "on", "Glows (emissive)", L:next(28)) then
      local glowOn = W.glow
      m.emissive = glowOn.on and (m.color or "#ffffff") or nil
      m.glow = glowOn.on and (m.glow or 20) or nil
      rebuildIt = true
    end
    if m.emissive then
      if colorField(L, "Glow colour", m, "emissive") then apply = true end
      if sliderRow(L, "Glow strength", m, "glow", 0, 200, { step = 1, format = "%.0f" }) then apply = true end
    end
  end
  if ui.toggle(node, "visible", "Visible", L:next(28)) then apply = true end

  if rebuildIt then markChanged(); recreate(i)
  elseif apply then markChanged(); scene.applyNode(o, node) end
end

local SHADOWS = { { value = "pcf", label = "Sharp (PCF)" }, { value = "soft", label = "Soft (PCSS)" }, { value = "vsm", label = "Smooth (VSM)" }, { value = "off", label = "Off" } }
local TONEMAPS = { { value = "agx", label = "AgX (natural)" }, { value = "aces", label = "ACES (film)" }, { value = "filmic", label = "Filmic" }, { value = "neutral", label = "Neutral" }, { value = "linear", label = "Linear" } }
local AA = { { value = "fxaa", label = "FXAA (fast)" }, { value = "msaa", label = "MSAA 4x" }, { value = "taa", label = "TAA (smooth)" }, { value = "none", label = "None" } }

local function inspectWorld(L)
  local changed = false
  sectionTitle(L, "SUN")
  W.sun = W.sun or {}
  W.sun.on = doc.sun ~= false and doc.sun ~= nil
  if ui.toggle(W.sun, "on", "Sun enabled", L:next(28)) then
    doc.sun = W.sun.on and scene.normalizeDoc({ objects = {} }).sun or false
    changed = true
  end
  if doc.sun then
    vec3Row(L, "Direction", doc.sun.direction, 0.1, function() changed = true end)
    if sliderRow(L, "Intensity (lux)", doc.sun, "intensity", 0, 150000, { step = 1000, format = "%.0f" }) then changed = true end
    if colorField(L, "Colour", doc.sun, "color") then changed = true end
    if ui.toggle(doc.sun, "shadows", "Shadows", L:next(28)) then changed = true end
  end
  sectionTitle(L, "SKY")
  W.sky = W.sky or {}
  W.sky.v = doc.sky == "environment" and "environment" or "color"
  if ui.dropdown(W.sky, "v", { { value = "environment", label = "Studio environment" }, { value = "color", label = "Plain colour" } }, L:next(30)) then
    doc.sky = W.sky.v == "environment" and "environment" or "#87b5e8"
    changed = true
  end
  if doc.sky ~= "environment" then
    W.skyColor = W.skyColor or {}
    W.skyColor.c = doc.sky
    if colorField(L, "Sky colour", W.skyColor, "c", "skycolour") then doc.sky = W.skyColor.c; changed = true end
  end
  sectionTitle(L, "QUALITY")
  local st = doc.settings
  local r = L:next(16); ui.label("Shadows", r, { size = 12, color = T.dim })
  if ui.dropdown(st, "shadows", SHADOWS, L:next(30)) then changed = true end
  r = L:next(16); ui.label("Anti-aliasing", r, { size = 12, color = T.dim })
  if ui.dropdown(st, "antialias", AA, L:next(30)) then changed = true end
  r = L:next(16); ui.label("Tone mapping", r, { size = 12, color = T.dim })
  if ui.dropdown(st, "tonemap", TONEMAPS, L:next(30)) then changed = true end
  if sliderRow(L, "Exposure (stops)", st, "exposure", -4, 4, { step = 0.1, format = "%.1f" }) then changed = true end
  W.bloom = W.bloom or {}
  W.bloom.v = type(st.bloom) == "number" and st.bloom or 0
  if sliderRow(L, "Bloom", W.bloom, "v", 0, 0.4, { step = 0.01 }) then st.bloom = W.bloom.v; changed = true end
  if ui.toggle(st, "ssao", "Ambient occlusion", L:next(28)) then changed = true end
  if ui.toggle(st, "reflections", "Screen reflections", L:next(28)) then changed = true end
  W.fog = W.fog or {}
  W.fog.on = type(st.fog) == "table"
  if ui.toggle(W.fog, "on", "Fog", L:next(28)) then
    st.fog = W.fog.on and { density = 0.05, color = "#cfd8e0" } or false
    changed = true
  end
  if type(st.fog) == "table" then
    if sliderRow(L, "Fog density", st.fog, "density", 0.001, 0.5, { step = 0.001, format = "%.3f" }) then changed = true end
    if colorField(L, "Fog colour", st.fog, "color") then changed = true end
  end
  if changed then markChanged(); scene.applyWorld(doc, true) end
end

local function inspectCamera(L)
  ui.text("Where the game's camera starts when the scene is loaded.", L.x, L.y, { wrap = L.w, size = 13, color = T.dim })
  L:space(40)
  local c = doc.camera
  vec3Row(L, "Position", c.position, 0.1, function() markChanged() end)
  vec3Row(L, "Looks at", c.target, 0.1, function() markChanged() end)
  if sliderRow(L, "Field of view", c, "fov", 15, 110, { step = 1, format = "%.0f" }) then markChanged() end
  L:space(6)
  if ui.button("Set from editor view", L:next(34), { style = "primary" }) then
    markChanged()
    c.position = { view.eye[1], view.eye[2], view.eye[3] }
    c.target = { view.target[1], view.target[2], view.target[3] }
    setStatus("Game camera set from the editor view")
  end
  if ui.button("Look through game camera", L:next(34)) then
    local dx, dy, dz = c.position[1] - c.target[1], c.position[2] - c.target[2], c.position[3] - c.target[3]
    view.dist = math.max(0.5, math.sqrt(dx * dx + dy * dy + dz * dz))
    view.target = { c.target[1], c.target[2], c.target[3] }
    view.pitch = math.deg(math.asin(dy / view.dist))
    view.yaw = math.deg(math.atan(dx, dz))
  end
end

-- ---------------------------------------------------------------- panels
local function drawToolbar(w)
  g.color(T.panel); g.rect("fill", 0, TAB_H, w, TOP_H-TAB_H)
  local x = 10
  local function tb(label, fn, opts)
    local bw = math.max(44, (g.measure(label, 14)) + 22)
    if ui.button(label, x, TAB_H+8, bw, TOP_H - TAB_H - 16, opts or { style = "ghost" }) then fn() end
    x = x + bw + 4
  end
  local function sep() g.color(T.line); g.rect("fill", x + 4, TAB_H+12, 1, TOP_H - TAB_H - 24); x = x + 12 end
  tb("New", function() markChanged(); doc = defaultDoc(); sel = nil; rebuild(); setStatus("New scene") end)
  tb("Open", function() pendingDialog = { id = forge.sys.openFile({ { name = "Forge scenes", pattern = "lua" } }, join(projectDir, "scenes")), kind = "open" } end)
  tb("Save", function() saveScene() end, { style = dirty and "primary" or "ghost", tooltip = "Ctrl+S" })
  tb("Save as", function() pendingDialog = { id = forge.sys.saveFile({ { name = "Forge scenes", pattern = "lua" } }, scenePath), kind = "saveas" } end)
  sep()
  tb("+ Box", function() addShape("box") end)
  tb("+ Sphere", function() addShape("sphere") end)
  tb("+ Cylinder", function() addShape("cylinder") end)
  tb("+ Plane", function() addShape("plane") end)
  tb("+ Model", function() pendingDialog = { id = forge.sys.openFile({ { name = "glTF models", pattern = "glb;gltf" } }, projectDir), kind = "model" } end)
  tb("+ Light", function() addLight("point") end)
  tb("+ Spot", function() addLight("spot") end)
  sep()
  tb("Duplicate", duplicate, { style = "ghost", tooltip = "Ctrl+D" })
  tb("Delete", deleteSelected, { style = "ghost", tooltip = "Delete key" })
  tb("Undo", undo, { style = "ghost", tooltip = "Ctrl+Z" })
  tb("Redo", redo, { style = "ghost", tooltip = "Ctrl+Y" })
  sep()
  tb("Move", function() mode = "move" end, { style = mode == "move" and "primary" or "ghost", tooltip = "W" })
  tb("Rotate", function() mode = "rotate" end, { style = mode == "rotate" and "primary" or "ghost", tooltip = "E" })
  tb("Scale", function() mode = "scale" end, { style = mode == "scale" and "primary" or "ghost", tooltip = "R" })
  if ui.button("Play", w - 100, TAB_H+8, 90, TOP_H - TAB_H - 16, { style = "primary", tooltip = "Save and run the project" }) then
    if script:hasChanges() then
      tab="script"
      script:openUnsaved()
      script.notice="Save your Lua edits before running the project."
      return
    end
    if dirty then saveScene() end
    if dirty then return end
    if playJob then setStatus("The project is already running."); return end
    playJob=forge.sys.spawn({ P.forge, "run", projectDir })
    setStatus(playJob and ("Running " .. baseName(projectDir)) or "Could not run the project.")
  end
end

local function drawOutline(x, y, w, h)
  g.color(T.panel); g.rect("fill", x, y, w, h)
  ui.label("SCENE", x + 14, y + 6, w, 22, { size = 12, color = T.dim })
  local entries = {
    { label = "World  (sun, sky, quality)", key = "world" },
    { label = "Game camera", key = "camera" },
  }
  for i, n in ipairs(doc.objects) do
    local tag = n.type == "light" and "L" or n.type:sub(1, 1):upper()
    entries[#entries + 1] = { label = n.name, key = i, tag = tag, hidden = n.visible == false }
  end
  outline.pick = nil
  for i, e in ipairs(entries) do if e.key == sel then outline.pick = i end end
  local changed = ui.list(outline, "pick", entries, x + 6, y + 32, w - 12, h - 40, {
    itemHeight = 30,
    draw = function(e, ix, iy, iw, ih, selected)
      if e.tag then
        g.color(T.control); g.rect("fill", ix, iy + 6, 18, 18, 4)
        ui.label(e.tag, ix, iy + 6, 18, 18, { size = 11, color = T.dim, align = "center" })
        ui.label(e.label, ix + 26, iy, iw - 26, ih, { size = 14, color = e.hidden and T.dim or (selected and T.accent or T.text) })
      else
        ui.label(e.label, ix, iy, iw, ih, { size = 14, color = selected and T.accent or T.dim })
      end
    end,
  })
  if changed then sel = entries[outline.pick].key end
end

local function drawInspector(x, y, w, h)
  g.color(T.panel); g.rect("fill", x, y, w, h)
  local title = sel == "world" and "WORLD" or sel == "camera" and "GAME CAMERA" or (type(sel) == "number" and "OBJECT") or "INSPECTOR"
  ui.label(title, x + 16, y + 6, w, 22, { size = 12, color = T.dim })
  local cy = ui.beginScroll("inspector", x, y + 32, w, h - 36)
  local L = ui.stack(x + 16, cy, w - 40, 8)
  if type(sel) == "number" and doc.objects[sel] then inspectObject(L, sel)
  elseif sel == "world" then inspectWorld(L)
  elseif sel == "camera" then inspectCamera(L)
  else
    ui.text("Click an object in the view or in the Scene list to edit it.\n\n"
      .. "Right-drag: orbit\nMiddle-drag or Shift+right-drag: pan\nWheel: zoom\nF: focus the selection\n"
      .. "W / E / R: move, rotate, scale handles (hold Ctrl to snap)\nDrag the white square to slide along the ground\nDrag the sun to aim the sunlight\n\nCtrl+Z / Ctrl+Y: undo / redo\nCtrl+S: save\nCtrl+D: duplicate\nDelete: remove",
      L.x, L.y, { wrap = L.w, size = 13, color = T.dim })
    L:space(260)
  end
  ui.endScroll(L.y - cy + 20)
end

-- ---------------------------------------------------------------- dialogs (file pickers)
local function pollDialog()
  if not pendingDialog then return end
  local res = forge.sys.dialogResult(pendingDialog.id)
  if res == "pending" then return end
  local d = pendingDialog
  pendingDialog = nil
  if not res then return end
  if d.kind == "open" then
    if dirty then saveScene() end
    openScene(res)
  elseif d.kind == "saveas" then
    if not res:lower():match("%.lua$") then res = res .. ".scene.lua" end
    saveScene(res)
  elseif d.kind == "model" then
    importModel(res)
  elseif d.kind == "replaceModel" and doc.objects[d.index] then
    local rel = relativeToProject(res)
    if rel then
      markChanged()
      doc.objects[d.index].path = rel
      recreate(d.index)
    else
      setStatus("Pick a model inside the project folder (use + Model to import one)")
    end
  end
end

-- ---------------------------------------------------------------- forge callbacks
local function showScript()
  if tab=="script" then return end
  tab="script"
  script:enter()
end

local function runScriptProject()
  if script:hasChanges() or dirty then
    script:openUnsaved()
    script.notice="Save your edits before running the project."
    return
  end
  if playJob then script.notice="This project is already running."; return end
  playJob=forge.sys.spawn({P.forge,"run",projectDir})
  script.notice=playJob and "Running "..baseName(projectDir) or "Could not run the project."
end

local function drawTabs(w)
  g.color("#13161d"); g.rect("fill",0,0,w,TAB_H)
  if not scriptOnly and ui.button("Scene",12,6,88,30,{style=tab=="scene" and "primary" or "ghost"}) then tab="scene" end
  local sx=scriptOnly and 12 or 108
  if ui.button(script:hasChanges() and "Script *" or "Script",sx,6,94,30,{style=tab=="script" and "primary" or "ghost"}) then showScript() end
  ui.label("FORGE EDITOR  /  "..baseName(projectDir),sx+110,6,w-sx-258,30,{size=13,color=T.dim})
  if tab=="script" and ui.button("VS Code",w-118,6,104,30,{style="ghost"}) then
    local path=projectDir..(script.current and "\\"..script.current or "")
    local uri=path:gsub("\\","/"):gsub("([^%w%-%._~/:])",function(ch) return ("%%%02X"):format(ch:byte()) end)
    if not forge.sys.open("vscode://file/"..uri) then forge.sys.open(projectDir) end
  end
end

function forge.load()
  if forge.fs.exists(gotoFile) then forge.fs.write(gotoFile, "") end   -- ignore old requests
  if scriptOnly then
    script:enter()
    if args[3] and args[4] then script:goTo(args[3],args[4]) end
    return
  end
  d3.grid(50, 1)          -- editor-only ground grid (not saved, not clickable)
  openScene(scenePath)
  if not forge.fs.exists(scenePath) then
    status = "New scene - it will be saved to " .. scenePath
  end
end

function forge.quit()
  if script:hasChanges() then
    showScript()
    script:openUnsaved()
    script.notice="Unsaved scripts: save with Ctrl+S or discard with Reload before closing."
    return true
  end
  if dirty then saveScene() end   -- preserve scene editor behavior
  return false
end

local function shortcuts()
  if ui.typing() then return end
  local ctrl = forge.input.ctrl()
  if ctrl and forge.input.pressed("s") then saveScene() end
  if ctrl and forge.input.pressed("z") then undo() end
  if ctrl and forge.input.pressed("y") then redo() end
  if ctrl and forge.input.pressed("d") then duplicate() end
  if forge.input.pressed("delete") then deleteSelected() end
  if forge.input.pressed("f") and not ctrl then focusSelected() end
  if not ctrl and not forge.input.isMouseDown(3) then
    if forge.input.pressed("w") then mode = "move" end
    if forge.input.pressed("e") then mode = "rotate" end
    if forge.input.pressed("r") then mode = "scale" end
  end
end

local function checkGotoRequest(dt)
  gotoTimer = gotoTimer + dt
  if gotoTimer < 0.4 then return end
  gotoTimer = 0
  local request = forge.fs.read(gotoFile)
  if not request or request == "" then return end
  forge.fs.write(gotoFile, "")
  local file, line = request:match("^([^\n]+)\n(%d+)")
  if not file then return end
  if tab ~= "script" then tab = "script"; script:enter() end
  script:goTo(file, line)
  if forge.window.show then forge.window.show(true) end
end

function forge.update(dt)
  checkGotoRequest(dt)
  if playJob and forge.sys.status(playJob)=="done" then playJob=nil end
  if tab=="scene" then
    pollDialog()
    shortcuts()
  end
end
function forge.textinput(text)
  if tab=="script" and not forge.input.ctrl() then script:type(text) end
end
function forge.keypressed(key)
  if tab=="script" then script:key(key,forge.input.ctrl(),forge.input.shift()) end
end

function forge.draw()
  local w, h = g.size()
  ui.begin()
  drawTabs(w)
  if tab=="script" then
    d3.viewport(0,0,1,1)
    script:draw(w,h,TAB_H,runScriptProject)
    local title="Forge Editor - "..baseName(projectDir).." - "..(script.current or "Scripts")
    if title~=lastTitle then forge.window.setTitle(title); lastTitle=title end
    ui.finish()
    return
  end
  VP = { x = LEFT_W, y = TOP_H, w = w - LEFT_W - RIGHT_W, h = h - TOP_H - BOTTOM_H }
  d3.viewport(VP.x, VP.y, VP.w, VP.h)
  viewportInput()
  applyView()

  -- viewport overlay
  g.clip(VP.x, VP.y, VP.w, VP.h)
  drawLightIcons()
  drawSun()
  drawSelection()
  -- gizmo mode badge
  ui.label("Mode: " .. mode:upper() .. "   (W move, E rotate, R scale)", VP.x + 12, VP.y + 8, 400, 22, { size = 12, color = T.dim })
  g.clip()

  drawToolbar(w)
  drawOutline(0, TOP_H, LEFT_W, h - TOP_H - BOTTOM_H)
  drawInspector(w - RIGHT_W, TOP_H, RIGHT_W, h - TOP_H - BOTTOM_H)

  -- status bar
  g.color(T.panel); g.rect("fill", 0, h - BOTTOM_H, w, BOTTOM_H)
  local name = baseName(scenePath) .. (dirty and "  (unsaved)" or "")
  ui.label(baseName(projectDir) .. "  /  " .. name .. "    " .. status, 12, h - BOTTOM_H, w - 24, BOTTOM_H, { size = 12, color = T.dim })
  local title = "Forge Editor - " .. baseName(projectDir) .. " - " .. name
  if title ~= lastTitle then forge.window.setTitle(title); lastTitle = title end

  ui.finish()
  closeChange()
end
