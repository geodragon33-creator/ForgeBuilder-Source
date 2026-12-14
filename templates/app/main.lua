-- {{NAME}} - a Forge Builder app
-- forge.load runs once, forge.update(dt) every frame, forge.draw() draws the frame.

local clicks = 0
local button = { x = 40, y = 140, w = 200, h = 48 }
local hover = false

local function inside(r, x, y)
  return x >= r.x and x <= r.x + r.w and y >= r.y and y <= r.y + r.h
end

function forge.load()
  print("{{NAME}} started")
end

function forge.update(dt)
  local mx, my = forge.input.mouse()
  hover = inside(button, mx, my)
end

function forge.draw()
  local w, h = forge.gfx.size()
  forge.gfx.clear("#16181d")

  -- header bar
  forge.gfx.color("#232733")
  forge.gfx.rect("fill", 0, 0, w, 64)
  forge.gfx.color("#ff9a3c")
  forge.gfx.text("{{NAME}}", 24, 16, 24)

  -- body
  forge.gfx.color("#c8ccd8")
  forge.gfx.text("Welcome to Forge Builder. Edit main.lua and save - the app reloads by itself.", 40, 92, 16)

  -- button
  forge.gfx.color(hover and "#ff9a3c" or "#e07a20")
  forge.gfx.rect("fill", button.x, button.y, button.w, button.h, 10)
  forge.gfx.color("#ffffff")
  forge.gfx.text("Click me", button.x, button.y + 12, 18, button.w, "center")

  forge.gfx.color("#c8ccd8")
  forge.gfx.text("Clicks: " .. clicks, 260, 152, 18)

  -- footer
  forge.gfx.color("#6b7080")
  forge.gfx.text(string.format("%.0f fps   %s", forge.time.fps(), forge.time.clock()), 24, h - 32, 14)
end

function forge.mousepressed(x, y, button_no)
  if button_no == 1 and inside(button, x, y) then
    clicks = clicks + 1
  end
end

function forge.keypressed(key)
  if key == "escape" then forge.window.close() end
end
