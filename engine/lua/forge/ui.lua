-- forge.ui - the Forge Builder UI kit (immediate mode)
--
--   local ui = require("forge.ui")
--   local state = { volume = 0.5, name = "", sound = true }
--   function forge.draw()
--     ui.begin()
--     if ui.button("Save", 20, 20, 120, 36) then save() end
--     ui.slider(state, "volume", 0, 1, 20, 70, 240, 28)
--     ui.finish()
--   end
--
-- Widgets that change a value take a table and a key, change table[key] directly,
-- and return true on the frame the value changed. No callbacks are needed: input is read
-- from the engine automatically.

local ui = {}

-- ---------------------------------------------------------------- theme
ui.theme = {
  bg       = "#14161b",   -- window background
  panel    = "#1b1e25",   -- panels, cards
  field    = "#101217",   -- text boxes, tracks
  control  = "#262a35",   -- buttons, checkboxes
  hover    = "#303544",
  line     = "#2f3442",   -- borders
  text     = "#e6e8ee",
  dim      = "#8c92a3",
  accent   = "#ff9a3c",
  accent2  = "#e07a20",
  popup    = "#0f1115",   -- dropdown list background
  danger   = "#e0564f",
  good     = "#59c27a",
  radius   = 8,
  size     = 15,          -- default text size
}

function ui.setTheme(t) for k, v in pairs(t) do ui.theme[k] = v end end

local T = ui.theme
local g = forge.gfx

-- ---------------------------------------------------------------- internal state
local S = {
  mx = 0, my = 0, down = false, pressed = false, released = false,
  wheelY = 0, used = false,
  active = nil,           -- id of the widget the mouse button went down on
  focus = nil,            -- id of the focused text box
  caret = {}, scroll = {}, sel = {},
  layer = 0, inputLayer = 0, modalThis = false, modalPrev = false,
  popup = nil, popupRect = nil, popupDraw = nil,
  clip = nil, clipStack = {},
  deferred = {},
  cursor = "arrow",
  hoverId = nil, hoverStart = 0, tooltip = nil,
  lastClickTime = 0, lastClickId = nil,
}
ui._state = S

local function idOf(t, key, extra)
  return tostring(t) .. "." .. tostring(key) .. (extra or "")
end

local function inRect(x, y, rx, ry, rw, rh)
  return x >= rx and x < rx + rw and y >= ry and y < ry + rh
end

local function fmt(v, f)
  if f then return string.format(f, v) end
  if math.type(v) == "integer" then return tostring(v) end
  return string.format("%.2f", v)
end

-- widgets accept either (x, y, w, h, opts) or ({x, y, w, h}, opts)
local function R(x, y, w, h, opts)
  if type(x) == "table" then return x[1], x[2], x[3], x[4], y end
  return x, y, w, h, opts
end
ui.rect = R

local function textH(size)
  local _, h = g.measure("Ag", size or T.size)
  return h
end

-- ---------------------------------------------------------------- frame
function ui.begin()
  S.mx, S.my = forge.input.mouse()
  S.down = forge.input.isMouseDown(1)
  S.pressed = forge.input.mousePressed(1)
  S.released = forge.input.mouseReleased(1)
  local _, wy = forge.input.wheel()
  S.wheelY = wy
  S.used = false
  S.layer = 0
  S.inputLayer = S.modalPrev and 1 or 0
  S.modalThis = false
  S.cursor = "arrow"
  S.deferred = {}
  S.clip, S.clipStack = nil, {}
  S.frameHover = nil
  S.blockedByPopup = S.popupRect ~= nil and inRect(S.mx, S.my, table.unpack(S.popupRect))
end

-- true when the mouse is over the rectangle and this layer may receive input
function ui.hover(x, y, w, h)
  if S.layer ~= S.inputLayer then return false end
  if S.blockedByPopup and not S.inPopup then return false end
  if S.clip and not inRect(S.mx, S.my, table.unpack(S.clip)) then return false end
  return inRect(S.mx, S.my, x, y, w, h)
end

-- press-and-release click on a rectangle; returns true once
local function clickBehavior(id, x, y, w, h)
  local hover = ui.hover(x, y, w, h)
  if hover then S.frameHover = id end
  if hover and S.pressed and not S.used then
    S.active = id
    S.used = true
  end
  local clicked = false
  if S.active == id and S.released then
    clicked = hover
    S.active = nil
  end
  return clicked, hover, S.active == id
end

local function setCursor(c) S.cursor = c end

local function tooltip(id, text)
  if not text then return end
  if S.frameHover == id then
    if S.hoverId ~= id then S.hoverId, S.hoverStart = id, forge.time.now() end
    if forge.time.now() - S.hoverStart > 0.5 then S.tooltip = text end
  end
end

function ui.finish()
  -- popups (dropdown lists) and tooltips are drawn last, on top of everything
  S.popupRect = nil
  if S.popupDraw then
    S.inPopup = true
    S.popupDraw()
    S.inPopup = false
    S.popupDraw = nil
  end
  for _, fn in ipairs(S.deferred) do fn() end
  if S.tooltip then
    local tw, th = g.measure(S.tooltip, 13, 320)
    local x, y = S.mx + 14, S.my + 20
    local w, h = g.size()
    if x + tw + 20 > w then x = w - tw - 20 end
    if y + th + 12 > h then y = S.my - th - 16 end
    g.color("#0b0c10"); g.rect("fill", x, y, tw + 16, th + 10, 6)
    g.color(T.line); g.rect("line", x + 0.5, y + 0.5, tw + 15, th + 9, 6)
    g.color(T.text); g.text(S.tooltip, x + 8, y + 5, 13, 320)
  end
  if S.frameHover ~= S.hoverId then S.hoverId = nil end
  S.tooltip = nil
  -- clicking anywhere else closes popups and removes text focus
  if S.pressed and not S.used then
    S.focus = nil
    S.popup = nil
  end
  if S.released then S.active = nil end
  S.modalPrev = S.modalThis
  forge.window.cursor(S.cursor)
end

-- ---------------------------------------------------------------- layout helper
-- local L = ui.stack(x, y, w, gap)
-- ui.button("OK", L:next(32))            -- next() gives a rectangle {x, y, w, h} under the previous one
-- local left, right = L:row(2, 32)        -- row() splits the line into equal rectangles
function ui.stack(x, y, w, gap)
  local st = { x = x, y = y, w = w, gap = gap or 8 }
  function st:next(h)
    local ry = self.y
    self.y = self.y + h + self.gap
    return { self.x, ry, self.w, h }
  end
  function st:space(h) self.y = self.y + (h or self.gap) end
  function st:row(n, h, gap)
    gap = gap or self.gap
    local cw = (self.w - gap * (n - 1)) / n
    local rects = {}
    for i = 1, n do rects[i] = { self.x + (i - 1) * (cw + gap), self.y, cw, h } end
    self.y = self.y + h + self.gap
    return table.unpack(rects)
  end
  return st
end

-- ---------------------------------------------------------------- basic drawing widgets
function ui.text(str, x, y, opts)
  opts = opts or {}
  g.color(opts.color or T.text)
  g.text(tostring(str), x, y, opts.size or T.size, opts.wrap and math.floor(opts.wrap) or 0, opts.align)
end

-- text vertically centred in a box; opts: size, color, align ("left"/"center"/"right")
function ui.label(str, x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  local size = opts.size or T.size
  g.color(opts.color or T.text)
  local th = textH(size)
  -- whole pixels: text drawn between pixels looks blurry and can lose its bottom edge
  local ty = math.floor(y + (h - th) / 2 + 0.5)
  if opts.align and opts.align ~= "left" then
    g.text(tostring(str), math.floor(x + 0.5), ty, size, math.floor(w), opts.align)
  else
    g.text(tostring(str), math.floor(x + 0.5), ty, size)
  end
end

function ui.panel(x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  g.color(opts.color or T.panel)
  g.rect("fill", x, y, w, h, opts.radius or T.radius + 2)
  if opts.border then g.color(T.line); g.rect("line", x + 0.5, y + 0.5, w - 1, h - 1, opts.radius or T.radius + 2) end
  local pad = opts.padding or 14
  local top = 0
  if opts.title then
    ui.label(opts.title, x + pad, y + 8, w - pad * 2, 26, { size = 14, color = T.dim })
    top = 32
  end
  return x + pad, y + pad + top - (opts.title and 8 or 0), w - pad * 2, h - pad * 2 - top + (opts.title and 8 or 0)
end

function ui.separator(x, y, w)
  g.color(T.line)
  g.rect("fill", x, y, w, 1)
end

function ui.image(path, x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  local iw, ih = g.imageSize(path)
  if not iw then return end
  local dw, dh, dx, dy = w, h, x, y
  if opts.fit ~= "stretch" then
    local s = opts.fit == "cover" and math.max(w / iw, h / ih) or math.min(w / iw, h / ih)
    dw, dh = iw * s, ih * s
    dx, dy = x + (w - dw) / 2, y + (h - dh) / 2
  end
  g.color(1, 1, 1, opts.alpha or 1)
  if opts.fit == "cover" then g.clip(x, y, w, h) end
  g.image(path, dx, dy, dw, dh)
  if opts.fit == "cover" then g.clip() end
end

function ui.progress(value, x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  value = math.max(0, math.min(1, value or 0))
  g.color(T.field); g.rect("fill", x, y, w, h, h / 2)
  if value > 0 then
    g.color(opts.color or T.accent)
    g.rect("fill", x, y, math.max(h, w * value), h, h / 2)
  end
  if opts.label then ui.label(opts.label, x, y, w, h, { size = 12, align = "center" }) end
end

-- ---------------------------------------------------------------- buttons
-- opts: style = "normal" | "primary" | "ghost" | "danger", disabled, tooltip, id, size
function ui.button(label, x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  local id = opts.id or ("btn." .. tostring(label) .. "@" .. math.floor(x) .. "," .. math.floor(y))
  local clicked, hover, held = false, false, false
  if not opts.disabled then clicked, hover, held = clickBehavior(id, x, y, w, h) end
  local style = opts.style or "normal"
  local bg, fg
  if style == "primary" then bg, fg = (hover or held) and T.accent or T.accent2, "#ffffff"
  elseif style == "danger" then bg, fg = (hover or held) and "#f06a62" or T.danger, "#ffffff"
  elseif style == "ghost" then bg, fg = (hover or held) and T.control or nil, T.text
  else bg, fg = (hover or held) and T.hover or T.control, T.text end
  if opts.disabled then bg, fg = (style == "ghost") and nil or T.panel, T.dim end
  if bg then g.color(bg); g.rect("fill", x, y + (held and 1 or 0), w, h, T.radius) end
  ui.label(label, x, y + (held and 1 or 0), w, h, { size = opts.size, color = fg, align = "center" })
  if hover then setCursor("hand") end
  tooltip(id, opts.tooltip)
  return clicked
end

-- ---------------------------------------------------------------- toggles
function ui.checkbox(t, key, label, x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  local id = opts.id or idOf(t, key, ".cb")
  local clicked, hover = clickBehavior(id, x, y, w, h)
  if clicked and not opts.disabled then t[key] = not t[key] end
  local b = math.min(h, 20)
  local by = y + (h - b) / 2
  g.color(t[key] and T.accent2 or (hover and T.hover or T.control))
  g.rect("fill", x, by, b, b, 5)
  if t[key] then
    g.color("#ffffff")
    g.line(x + b * 0.25, by + b * 0.52, x + b * 0.43, by + b * 0.7, 2.2)
    g.line(x + b * 0.43, by + b * 0.7, x + b * 0.76, by + b * 0.3, 2.2)
  end
  if label then ui.label(label, x + b + 10, y, w - b - 10, h, { color = opts.disabled and T.dim or T.text }) end
  if hover then setCursor("hand") end
  tooltip(id, opts.tooltip)
  return clicked and not opts.disabled
end

function ui.toggle(t, key, label, x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  local id = opts.id or idOf(t, key, ".tg")
  local clicked, hover = clickBehavior(id, x, y, w, h)
  if clicked and not opts.disabled then t[key] = not t[key] end
  local sw, sh = 40, 22
  local sy = y + (h - sh) / 2
  g.color(t[key] and T.accent2 or (hover and T.hover or T.control))
  g.rect("fill", x, sy, sw, sh, sh / 2)
  g.color("#ffffff")
  g.circle("fill", t[key] and (x + sw - sh / 2) or (x + sh / 2), sy + sh / 2, sh / 2 - 3)
  if label then ui.label(label, x + sw + 10, y, w - sw - 10, h) end
  if hover then setCursor("hand") end
  tooltip(id, opts.tooltip)
  return clicked and not opts.disabled
end

function ui.radio(t, key, value, label, x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  local id = opts.id or idOf(t, key, ".rd." .. tostring(value))
  local clicked, hover = clickBehavior(id, x, y, w, h)
  local changed = false
  if clicked and t[key] ~= value then t[key] = value; changed = true end
  local r = math.min(h, 20) / 2
  g.color(hover and T.hover or T.control)
  g.circle("fill", x + r, y + h / 2, r)
  if t[key] == value then g.color(T.accent); g.circle("fill", x + r, y + h / 2, r - 5) end
  if label then ui.label(label, x + r * 2 + 10, y, w - r * 2 - 10, h) end
  if hover then setCursor("hand") end
  return changed
end

-- ---------------------------------------------------------------- tabs
function ui.tabs(t, key, names, x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  local changed = false
  local tw = w / #names
  g.color(T.field); g.rect("fill", x, y, w, h, T.radius)
  for i, name in ipairs(names) do
    local tx = x + (i - 1) * tw
    local id = idOf(t, key, ".tab" .. i)
    local clicked, hover = clickBehavior(id, tx, y, tw, h)
    if clicked and t[key] ~= i then t[key] = i; changed = true end
    local sel = t[key] == i
    if sel then g.color(T.control); g.rect("fill", tx + 3, y + 3, tw - 6, h - 6, T.radius - 2) end
    ui.label(name, tx, y, tw, h, { color = sel and T.accent or (hover and T.text or T.dim), align = "center" })
    if hover then setCursor("hand") end
  end
  return changed
end

-- ---------------------------------------------------------------- slider
-- opts: step, format (e.g. "%.0f%%"), label, showValue (default true)
function ui.slider(t, key, min, max, x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  local id = opts.id or idOf(t, key, ".sl")
  local _, hover, held = clickBehavior(id, x, y, w, h)
  local v = t[key] or min
  local changed = false
  local valueW = opts.showValue == false and 0 or 56
  local tx, tw = x, w - valueW
  if held then
    local f = math.max(0, math.min(1, (S.mx - tx) / tw))
    local nv = min + f * (max - min)
    if opts.step then nv = math.floor(nv / opts.step + 0.5) * opts.step end
    if math.type(min) == "integer" and math.type(max) == "integer" and not opts.step then nv = math.floor(nv + 0.5) end
    if nv ~= v then t[key] = nv; v = nv; changed = true end
  end
  local f = (max > min) and (v - min) / (max - min) or 0
  local ty = y + h / 2 - 3
  g.color(T.field); g.rect("fill", tx, ty, tw, 6, 3)
  g.color(T.accent2); g.rect("fill", tx, ty, math.max(6, tw * f), 6, 3)
  g.color((hover or held) and "#ffffff" or "#dfe2ea")
  g.circle("fill", tx + tw * f, y + h / 2, held and 9 or 8)
  if valueW > 0 then
    ui.label(fmt(v, opts.format), x + w - valueW + 6, y, valueW - 6, h, { size = 13, color = T.dim, align = "right" })
  end
  if hover or held then setCursor("hand") end
  tooltip(id, opts.tooltip)
  return changed
end

-- ---------------------------------------------------------------- number field (drag to change)
-- opts: step (default 0.1, or 1 for integers), min, max, format, label
function ui.number(t, key, x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  local id = opts.id or idOf(t, key, ".num")
  local v = t[key] or 0
  local step = opts.step or (math.type(v) == "integer" and 1 or 0.1)
  local changed = false
  local aw = 22
  -- arrows
  if ui.button("<", x, y, aw, h, { style = "ghost", id = id .. ".dec" }) then v = v - step; changed = true end
  if ui.button(">", x + w - aw, y, aw, h, { style = "ghost", id = id .. ".inc" }) then v = v + step; changed = true end
  -- drag area
  local fx, fw = x + aw, w - aw * 2
  local _, hover, held = clickBehavior(id, fx, y, fw, h)
  if held then
    S.dragAcc = (S.dragAcc or 0) + (S.mx - (S.dragLastX or S.mx))
    local steps = math.floor(math.abs(S.dragAcc) / 6)
    if steps > 0 then
      local dir = S.dragAcc > 0 and 1 or -1
      v = v + dir * steps * step * (forge.input.shift() and 10 or 1)
      S.dragAcc = S.dragAcc - dir * steps * 6
      changed = true
    end
    S.dragLastX = S.mx
  elseif S.active == nil then
    S.dragAcc, S.dragLastX = 0, nil
  end
  if opts.min then v = math.max(opts.min, v) end
  if opts.max then v = math.min(opts.max, v) end
  if changed then
    if math.type(step) == "float" then v = math.floor(v / step + 0.5) * step end
    t[key] = v
  end
  g.color(T.field); g.rect("fill", fx, y, fw, h, 4)
  local text = (opts.label and (opts.label .. "  ") or "") .. fmt(t[key] or 0, opts.format)
  ui.label(text, fx, y, fw, h, { size = 13, align = "center", color = (hover or held) and T.text or T.dim })
  if hover or held then setCursor("resize_h") end
  tooltip(id, opts.tooltip or "Drag left/right (hold Shift for big steps)")
  return changed
end

-- ---------------------------------------------------------------- text box
-- opts: placeholder, password, maxLength, size. Returns changed, submitted (Enter pressed)
local function utf8Prev(s, i)    -- byte index before position i (positions are byte offsets 0..#s)
  if i <= 0 then return 0 end
  local p = i
  repeat p = p - 1 until p <= 0 or (s:byte(p + 1) or 0) & 0xC0 ~= 0x80
  return p
end
local function utf8Next(s, i)
  if i >= #s then return #s end
  local p = i + 1
  while p < #s and (s:byte(p + 1) or 0) & 0xC0 == 0x80 do p = p + 1 end
  return p
end

function ui.textbox(t, key, x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  local id = opts.id or idOf(t, key, ".tb")
  local str = tostring(t[key] or "")
  local size = opts.size or T.size
  local clicked, hover = clickBehavior(id, x, y, w, h)
  if S.active == id and S.pressed then S.focus = id end
  if clicked then S.focus = id end
  local focused = S.focus == id
  local changed, submitted = false, false
  local caret = S.caret[id] or #str
  if caret > #str then caret = #str end

  if focused then
    if S.sel[id] == nil and S.lastFocus ~= id then caret = #str end
    S.lastFocus = id
    local selectAll = S.sel[id]
    local function insert(txt)
      txt = txt:gsub("[\r\n\t]", " ")
      if selectAll then str, caret, selectAll = "", 0, false end
      if opts.maxLength and utf8.len(str) and (utf8.len(str) + (utf8.len(txt) or #txt)) > opts.maxLength then return end
      str = str:sub(1, caret) .. txt .. str:sub(caret + 1)
      caret = caret + #txt
      changed = true
    end
    local typed = forge.input.typed()
    if typed ~= "" then insert(typed) end
    for _, k in ipairs(forge.input.keysPressed()) do
      local ctrl = forge.input.ctrl()
      if k == "backspace" then
        if selectAll then str, caret, selectAll = "", 0, false; changed = true
        elseif caret > 0 then local p = utf8Prev(str, caret); str = str:sub(1, p) .. str:sub(caret + 1); caret = p; changed = true end
      elseif k == "delete" then
        if selectAll then str, caret, selectAll = "", 0, false; changed = true
        elseif caret < #str then local n = utf8Next(str, caret); str = str:sub(1, caret) .. str:sub(n + 1); changed = true end
      elseif k == "left" then caret = utf8Prev(str, caret); selectAll = false
      elseif k == "right" then caret = utf8Next(str, caret); selectAll = false
      elseif k == "home" then caret = 0; selectAll = false
      elseif k == "end" then caret = #str; selectAll = false
      elseif k == "return" or k == "keypad enter" then submitted = true
      elseif k == "escape" or k == "tab" then S.focus = nil
      elseif ctrl and k == "a" then selectAll = true
      elseif ctrl and k == "c" then forge.sys.setClipboard(str)
      elseif ctrl and k == "v" then insert(forge.sys.getClipboard())
      end
    end
    S.sel[id] = selectAll or false
  else
    if S.lastFocus == id then S.lastFocus = nil end
    S.sel[id] = nil
  end
  if changed then t[key] = str end
  S.caret[id] = caret

  -- draw
  g.color(T.field); g.rect("fill", x, y, w, h, T.radius)
  g.color(focused and T.accent or (hover and T.hover or T.line))
  g.rect("line", x + 0.5, y + 0.5, w - 1, h - 1, T.radius)
  local shown = opts.password and string.rep("*", utf8.len(str) or #str) or str
  local pad = 10
  local th = textH(size)
  local ty = y + (h - th) / 2
  local prevClip = S.clip
  g.clip(math.floor(x + 2), math.floor(y), math.floor(w - 4), math.floor(h))
  if str == "" and not focused then
    g.color(T.dim); g.text(opts.placeholder or "", x + pad, ty, size)
  else
    local caretText = opts.password and string.rep("*", utf8.len(str:sub(1, caret)) or caret) or str:sub(1, caret)
    local cw = g.measure(caretText, size)
    if caretText == "" then cw = 0 end
    local offset = math.max(0, cw - (w - pad * 2))
    if S.sel[id] then
      local sw = g.measure(shown, size)
      g.color(T.accent2); g.rect("fill", x + pad - offset, ty, sw, th)
    end
    g.color(T.text); g.text(shown, x + pad - offset, ty, size)
    if focused and math.floor(forge.time.now() * 2) % 2 == 0 then
      g.color(T.accent); g.rect("fill", x + pad - offset + cw, ty + 2, 2, th - 4)
    end
  end
  if prevClip then g.clip(table.unpack(prevClip)) else g.clip() end
  if hover then setCursor("text") end
  tooltip(id, opts.tooltip)
  return changed, submitted
end

-- ---------------------------------------------------------------- dropdown
-- options: { "Low", "High" } or { {value = 1, label = "Low"}, ... }. t[key] holds the value.
function ui.dropdown(t, key, options, x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  local id = opts.id or idOf(t, key, ".dd")
  local function optValue(o) return type(o) == "table" and o.value or o end
  local function optLabel(o) return type(o) == "table" and (o.label or tostring(o.value)) or tostring(o) end
  -- a choice made in the popup (drawn at the end of the last frame) is applied here
  local changed = false
  if S.ddPending and S.ddPending.id == id then
    t[key] = S.ddPending.value
    S.ddPending = nil
    changed = true
  end
  local current = "-"
  for _, o in ipairs(options) do if optValue(o) == t[key] then current = optLabel(o) end end
  local clicked, hover = clickBehavior(id, x, y, w, h)
  if clicked then S.popup = (S.popup == id) and nil or id end
  local open = S.popup == id
  g.color(open and T.hover or (hover and T.hover or T.control))
  g.rect("fill", x, y, w, h, T.radius)
  ui.label(current, x + 12, y, w - 36, h)
  g.color(T.dim)
  local ax, ay = x + w - 20, y + h / 2
  g.polygon("fill", open and { ax - 5, ay + 3, ax + 5, ay + 3, ax, ay - 3 } or { ax - 5, ay - 3, ax + 5, ay - 3, ax, ay + 3 })
  if hover then setCursor("hand") end
  if open then
    local ih = h
    local ph = math.min(#options * ih + 8, opts.maxHeight or 320)
    local _, wh = g.size()
    local py = y + h + 4
    if py + ph > wh then py = y - ph - 4 end
    S.popupRect = { x, py, w, ph }
    S.popupDraw = function()
      g.color(T.popup); g.rect("fill", x, py, w, ph, T.radius)
      g.color(T.line); g.rect("line", x + 0.5, py + 0.5, w - 1, ph - 1, T.radius)
      for i, o in ipairs(options) do
        local oy = py + 4 + (i - 1) * ih
        if oy + ih > py + ph then break end
        local oc, oh = clickBehavior(id .. ".opt" .. i, x + 4, oy, w - 8, ih)
        if oh or optValue(o) == t[key] then
          g.color(oh and T.hover or T.control); g.rect("fill", x + 4, oy, w - 8, ih, T.radius - 2)
        end
        ui.label(optLabel(o), x + 14, oy, w - 28, ih, { color = optValue(o) == t[key] and T.accent or T.text })
        if oh then setCursor("hand") end
        if oc then
          if t[key] ~= optValue(o) then S.ddPending = { id = id, value = optValue(o) } end
          S.popup = nil
        end
      end
    end
  end
  return changed
end

-- ---------------------------------------------------------------- scroll areas
-- local cy = ui.beginScroll("files", x, y, w, h)   -- draw content starting at cy
-- ui.endScroll(contentHeight)
function ui.beginScroll(id, x, y, w, h)
  x, y, w, h = R(x, y, w, h)
  local st = S.scroll[id] or { y = 0, content = 0 }
  S.scroll[id] = st
  local maxY = math.max(0, st.content - h)
  if ui.hover(x, y, w, h) and S.wheelY ~= 0 then
    st.y = st.y - S.wheelY * 48
  end
  st.y = math.max(0, math.min(maxY, st.y))
  st.rect = { x, y, w, h }
  table.insert(S.clipStack, S.clip or false)
  S.clip = { x, y, w, h }
  g.clip(math.floor(x), math.floor(y), math.ceil(w), math.ceil(h))
  S.currentScroll = st
  return y - st.y, st.y
end

function ui.endScroll(contentHeight)
  local st = S.currentScroll
  local prev = table.remove(S.clipStack)
  S.clip = prev or nil
  if prev then g.clip(math.floor(prev[1]), math.floor(prev[2]), math.ceil(prev[3]), math.ceil(prev[4])) else g.clip() end
  if not st then return end
  st.content = contentHeight or st.content
  local x, y, w, h = table.unpack(st.rect)
  if st.content > h then
    local bh = math.max(30, h * h / st.content)
    local by = y + (h - bh) * (st.y / (st.content - h))
    g.color(1, 1, 1, 0.18)
    g.rect("fill", x + w - 6, by, 4, bh, 2)
  end
  S.currentScroll = nil
end

-- ---------------------------------------------------------------- list
-- items: array of strings, or tables with .label (and anything else).
-- t[key] holds the selected index. opts: itemHeight, draw = function(item, x, y, w, h, selected, hover)
function ui.list(t, key, items, x, y, w, h, opts)
  x, y, w, h, opts = R(x, y, w, h, opts)
  opts = opts or {}
  local id = opts.id or idOf(t, key, ".list")
  local ih = opts.itemHeight or 32
  local changed = false
  g.color(T.field); g.rect("fill", x, y, w, h, T.radius)
  local cy = ui.beginScroll(id, x, y + 4, w, h - 8)
  for i, item in ipairs(items) do
    local iy = cy + (i - 1) * ih
    if iy + ih >= y and iy <= y + h then
      local clicked, hover = clickBehavior(id .. "." .. i, x + 4, iy, w - 12, ih)
      local sel = t[key] == i
      if sel or hover then
        g.color(sel and T.control or "#1c2029"); g.rect("fill", x + 4, iy, w - 12, ih, T.radius - 2)
        if sel then g.color(T.accent); g.rect("fill", x + 4, iy + 6, 3, ih - 12, 1) end
      end
      if opts.draw then opts.draw(item, x + 12, iy, w - 24, ih, sel, hover)
      else ui.label(type(item) == "table" and (item.label or item.name or "?") or tostring(item), x + 14, iy, w - 28, ih) end
      if clicked and t[key] ~= i then t[key] = i; changed = true end
      if hover then setCursor("hand") end
    end
  end
  ui.endScroll(#items * ih)
  return changed
end

-- ---------------------------------------------------------------- dialogs
-- if state.showDialog then
--   local x, y, w, h, closed = ui.beginDialog("Settings", 480, 300)
--   ... widgets ...
--   ui.endDialog()
--   if closed then state.showDialog = false end
-- end
function ui.beginDialog(title, w, h, opts)
  opts = opts or {}
  S.modalThis = true
  local sw, sh = g.size()
  -- dim the background (drawn before the dialog's layer becomes active)
  g.color(0, 0, 0, 0.55); g.rect("fill", 0, 0, sw, sh)
  S.layer = 1
  local x, y = math.floor((sw - w) / 2), math.floor((sh - h) / 2)
  g.color(T.panel); g.rect("fill", x, y, w, h, 14)
  g.color(T.line); g.rect("line", x + 0.5, y + 0.5, w - 1, h - 1, 14)
  ui.label(title or "", x + 20, y + 12, w - 80, 32, { size = 19 })
  local closed = false
  if opts.closable ~= false then
    if ui.button("x", x + w - 44, y + 12, 30, 30, { style = "ghost", id = "dlg.close." .. tostring(title) }) then closed = true end
    if forge.input.pressed("escape") then closed = true end
  end
  return x + 20, y + 56, w - 40, h - 76, closed
end

function ui.endDialog()
  S.layer = 0
end

-- true while a text box has keyboard focus (so apps can ignore their own shortcuts)
function ui.typing() return S.focus ~= nil end

return ui
