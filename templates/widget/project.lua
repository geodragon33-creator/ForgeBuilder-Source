-- Project settings for a desktop widget (transparent, borderless, draggable).
return {
  name    = "{{NAME}}",
  version = "1.0.0",
  main    = "main.lua",
  icon    = "icon.png",
  fps     = 30,               -- widgets don't need more; keeps CPU use low

  window = {
    title         = "{{NAME}}",
    width         = 320,
    height        = 160,
    borderless    = true,     -- no title bar
    transparent   = true,     -- see-through background
    draggable     = true,     -- drag anywhere to move (buttons opt out with addNoDragArea)
    resizable     = false,
    always_on_top = false,
    skip_taskbar  = true,     -- don't show in the taskbar
    display       = 1,        -- which monitor (1 = main)
    x = 40, y = 40,           -- position on that monitor (leave out to center)
  },
}
