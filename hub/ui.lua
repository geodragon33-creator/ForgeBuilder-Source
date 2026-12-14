-- Small immediate-mode UI helpers for Forge Builder apps.
-- Call ui.beginFrame() at the start of forge.draw and ui.endFrame() at the end.
-- Feed input with ui.mousepressed(x, y, b) / ui.mousereleased(x, y, b) / ui.wheel(dx, dy).
local ui = {}

ui.theme = {
  bg        = "#14161b",
  panel     = "#1b1e25",
  panel2    = "#222631",
  line      = "#2c313d",
  text      = "#e6e8ee",
  dim       = "#8c92a3",
  accent    = "#ff9a3c",
  accent2   = "#e07a20",
  danger    = "#e0564f",
  good      = "#59c27a",
}

ui.mx, ui.my = 0, 0
ui.clicked = false      -- left button went down this frame (not yet used by a widget)
ui.wheelY = 0
ui.layer = 0            -- widgets only react when ui.layer == ui.activeLayer (for dialogs)
ui.activeLayer = 0
ui.cursorHand = false

function ui.beginFrame()
  ui.mx, ui.my = forge.input.mouse()
end

function ui.endFrame()
  ui.clicked = false
  ui.wheelY = 0
end

function ui.mousepressed(x, y, b) if b == 1 then ui.clicked = true end end
function ui.wheel(dx, dy) ui.wheelY = ui.wheelY + dy end

function ui.inside(x, y, w, h)
  return ui.mx >= x and ui.mx < x + w and ui.my >= y and ui.my < y + h
end

function ui.active() return ui.layer == ui.activeLayer end

-- true once when clicked inside the rectangle
function ui.hit(x, y, w, h)
  if ui.active() and ui.clicked and ui.inside(x, y, w, h) then
    ui.clicked = false
    return true
  end
  return false
end

function ui.textHeight(size)
  local _, h = forge.gfx.measure("Ag", size)
  return h
end

-- text vertically centred in a box
function ui.label(text, x, y, w, h, size, color, align)
  size = size or 15
  forge.gfx.color(color or ui.theme.text)
  local th = ui.textHeight(size)
  forge.gfx.text(text, x, y + (h - th) / 2, size, align and math.floor(w) or 0, align or "left")
end

-- styles: "primary", "normal", "ghost", "danger"
function ui.button(text, x, y, w, h, style, disabled)
  style = style or "normal"
  local t = ui.theme
  local hover = ui.active() and not disabled and ui.inside(x, y, w, h)
  local bg, fg = t.panel2, t.text
  if style == "primary" then bg, fg = hover and t.accent or t.accent2, "#ffffff"
  elseif style == "danger" then bg, fg = hover and "#f06a62" or t.danger, "#ffffff"
  elseif style == "ghost" then bg = hover and t.panel2 or nil
  else bg = hover and t.line or t.panel2 end
  if disabled then bg, fg = t.panel, t.dim end
  if bg then
    forge.gfx.color(bg)
    forge.gfx.rect("fill", x, y, w, h, 8)
  end
  ui.label(text, x, y, w, h, 15, fg, "center")
  if disabled then return false end
  return ui.hit(x, y, w, h)
end

function ui.panel(x, y, w, h, color, radius)
  forge.gfx.color(color or ui.theme.panel)
  forge.gfx.rect("fill", x, y, w, h, radius or 10)
end

-- simple single-line text box; state = { text = "", focus = bool }
function ui.textbox(state, x, y, w, h, placeholder)
  local t = ui.theme
  if ui.hit(x, y, w, h) then state.focus = true end
  forge.gfx.color(t.bg)
  forge.gfx.rect("fill", x, y, w, h, 8)
  forge.gfx.color(state.focus and t.accent or t.line)
  forge.gfx.rect("line", x + 0.5, y + 0.5, w - 1, h - 1, 8)
  local shown = state.text
  if shown == "" and not state.focus then
    ui.label(placeholder or "", x + 12, y, w - 24, h, 16, t.dim)
  else
    local caret = (state.focus and math.floor(forge.time.now() * 2) % 2 == 0) and "|" or ""
    ui.label(shown .. caret, x + 12, y, w - 24, h, 16, t.text)
  end
end

return ui
