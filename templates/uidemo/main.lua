-- {{NAME}} - every widget in the Forge Builder UI kit
local ui = require("forge.ui")
local T = ui.theme

local s = {
  sound = true, autosave = false, dark = true,
  quality = "high", volume = 0.7, size = 24, speed = 1.0,
  name = "", password = "", city = "Boston",
  tab = 1, pick = 1, showDialog = false, clicks = 0,
}
local cities = { "Boston", "New York", "Chicago", "Denver", "Seattle", "Austin" }
local files = {}
for i = 1, 40 do files[i] = { label = string.format("Project file %02d.lua", i) } end
local log = "Ready."

function forge.draw()
  local w, h = forge.gfx.size()
  ui.begin()
  forge.gfx.clear(T.bg)

  -- header
  forge.gfx.color(T.panel); forge.gfx.rect("fill", 0, 0, w, 56)
  ui.label("{{NAME}}", 20, 6, 400, 26, { size = 20 })
  ui.label("Forge Builder UI kit", 20, 32, 400, 18, { size = 12, color = T.dim })
  if ui.button("Open dialog", w - 160, 10, 140, 36, { style = "primary" }) then s.showDialog = true end

  local colW = (w - 80) / 3
  local top = 76

  -- column 1: buttons and toggles
  local x, y, cw, ch = ui.panel(20, top, colW, h - top - 60, { title = "BUTTONS & TOGGLES" })
  local L = ui.stack(x, y, cw, 10)
  local a, b = L:row(2, 36)
  if ui.button("Normal", a[1], a[2], a[3], a[4]) then s.clicks = s.clicks + 1; log = "Normal clicked" end
  if ui.button("Primary", b[1], b[2], b[3], b[4], { style = "primary", tooltip = "The main action" }) then log = "Primary clicked" end
  a, b = L:row(2, 36)
  if ui.button("Ghost", a[1], a[2], a[3], a[4], { style = "ghost" }) then log = "Ghost clicked" end
  if ui.button("Delete", b[1], b[2], b[3], b[4], { style = "danger" }) then log = "Danger clicked" end
  ui.button("Disabled", L:next(36), { disabled = true })
  L:space(6)
  if ui.checkbox(s, "sound", "Play sounds", L:next(28)) then log = "Sound: " .. tostring(s.sound) end
  if ui.checkbox(s, "autosave", "Auto-save every minute", L:next(28)) then log = "Autosave: " .. tostring(s.autosave) end
  if ui.toggle(s, "dark", "Dark mode", L:next(30)) then log = "Dark mode: " .. tostring(s.dark) end
  L:space(6)
  ui.label("Quality", x, L.y, cw, 20, { size = 13, color = T.dim }); L:space(24)
  for _, q in ipairs({ "low", "medium", "high" }) do
    if ui.radio(s, "quality", q, q:sub(1, 1):upper() .. q:sub(2), L:next(26)) then log = "Quality: " .. q end
  end

  -- column 2: values and text
  x, y, cw, ch = ui.panel(40 + colW, top, colW, h - top - 60, { title = "VALUES & TEXT" })
  L = ui.stack(x, y, cw, 10)
  ui.label("Volume", x, L.y, cw, 18, { size = 13, color = T.dim }); L:space(20)
  ui.slider(s, "volume", 0, 1, L:next(28))
  ui.label("Font size", x, L.y, cw, 18, { size = 13, color = T.dim }); L:space(20)
  ui.slider(s, "size", 8, 72, L:next(28), { step = 1, format = "%d px" })
  ui.label("Speed (drag or use arrows)", x, L.y, cw, 18, { size = 13, color = T.dim }); L:space(20)
  ui.number(s, "speed", L:next(30), { step = 0.1, min = 0, max = 10, format = "%.1fx" })
  L:space(4)
  local _, submitted = ui.textbox(s, "name", L:next(38), { placeholder = "Your name" })
  if submitted then log = "Hello, " .. (s.name ~= "" and s.name or "stranger") .. "!" end
  ui.textbox(s, "password", L:next(38), { placeholder = "Password", password = true })
  ui.label("City", x, L.y, cw, 18, { size = 13, color = T.dim }); L:space(20)
  if ui.dropdown(s, "city", cities, L:next(36)) then log = "City: " .. s.city end
  L:space(4)
  ui.progress(s.volume, L:next(18), { label = string.format("%d%%", s.volume * 100) })

  -- column 3: tabs and list
  x, y, cw, ch = ui.panel(60 + colW * 2, top, colW, h - top - 60, { title = "TABS & LISTS" })
  ui.tabs(s, "tab", { "Files", "About" }, x, y, cw, 34)
  if s.tab == 1 then
    if ui.list(s, "pick", files, x, y + 46, cw, ch - 46) then log = "Selected " .. files[s.pick].label end
  else
    ui.text("Forge Builder's UI kit draws everything with the engine's own 2D renderer. "
      .. "Every widget is one function call, and values live in your own tables.",
      x, y + 50, { wrap = cw, color = T.dim, size = 14 })
  end

  -- status bar
  forge.gfx.color(T.panel); forge.gfx.rect("fill", 0, h - 36, w, 36)
  ui.label(log .. "   |   clicks: " .. s.clicks, 20, h - 36, w - 40, 36, { size = 13, color = T.dim })

  -- dialog
  if s.showDialog then
    local dx, dy, dw, dh, closed = ui.beginDialog("Settings", 460, 260)
    ui.text("Dialogs block the rest of the window until closed.", dx, dy, { wrap = dw, color = T.dim, size = 14 })
    ui.toggle(s, "sound", "Play sounds", dx, dy + 44, dw, 30)
    if ui.button("Done", dx + dw - 120, dy + dh - 40, 120, 40, { style = "primary" }) then closed = true end
    ui.endDialog()
    if closed then s.showDialog = false; log = "Dialog closed" end
  end

  ui.finish()
end
