-- {{NAME}} - a Forge Builder 3D scene
-- The scene itself lives in scenes/main.scene.lua - open it in Forge Hub with "Edit scene".
-- Units are meters. Y is up. Rotations are in degrees.

local scene = require("forge.scene")
local objects = {}
local spin = 0

function forge.load()
  objects = scene.load("scenes/main.scene.lua")   -- builds everything and returns objects by name
end

function forge.update(dt)
  -- game logic: slowly turn the block if the scene has one
  local block = objects["Forge Block"]
  if block then
    spin = spin + dt * 15
    local x, _, z = block:rotation()
    block:rotation(x, spin, z)
  end
end

function forge.draw()
  -- 2D drawing works on top of the 3D scene
  forge.gfx.color(0, 0, 0, 0.45)
  forge.gfx.rect("fill", 16, 16, 300, 64, 10)
  forge.gfx.color("#ff9a3c")
  forge.gfx.text("{{NAME}}", 30, 24, 22)
  forge.gfx.color("#c8ccd8")
  forge.gfx.text(string.format("Forge Builder 3D   %.0f fps", forge.time.fps()), 30, 52, 14)
end

function forge.keypressed(key)
  if key == "escape" then forge.window.close() end
end
