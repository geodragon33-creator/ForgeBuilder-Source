-- {{NAME}} - a Forge Builder desktop widget (clock)

local close = { x = 0, y = 10, w = 22, h = 22 }

function forge.draw()
  local w, h = forge.gfx.size()
  forge.gfx.clear(0, 0, 0, 0)                 -- fully transparent

  -- rounded glass panel
  forge.gfx.color(0.08, 0.09, 0.12, 0.85)
  forge.gfx.rect("fill", 0, 0, w, h, 18)
  forge.gfx.color(1, 0.6, 0.24, 0.9)
  forge.gfx.rect("line", 0.5, 0.5, w - 1, h - 1, 18)   -- inset so the whole border is visible

  -- time and date
  forge.gfx.color("#ffffff")
  forge.gfx.text(forge.time.clock("%H:%M"), 0, 28, 56, w, "center")
  forge.gfx.color("#9aa0b0")
  forge.gfx.text(forge.time.clock("%A, %d %B %Y"), 0, 108, 16, w, "center")

  -- close button (excluded from dragging)
  close.x = w - 32
  forge.window.clearDragAreas()
  forge.window.addNoDragArea(close.x, close.y, close.w, close.h)
  forge.gfx.color(1, 1, 1, 0.5)
  forge.gfx.text("x", close.x, close.y, 16, close.w, "center")
end

function forge.mousepressed(x, y, b)
  if b == 1 and x >= close.x and x <= close.x + close.w and y >= close.y and y <= close.y + close.h then
    forge.window.close()
  end
end
