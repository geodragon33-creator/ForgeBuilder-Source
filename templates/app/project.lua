-- Project settings for Forge Builder. Edit freely.
return {
  name    = "{{NAME}}",
  version = "1.0.0",
  main    = "main.lua",     -- first script that runs
  icon    = "icon.png",     -- window, taskbar and .exe icon (square PNG, 256x256 is ideal)
  fps     = 0,              -- 0 = match the monitor; set e.g. 30 to save CPU

  window = {
    title     = "{{NAME}}",
    width     = 960,
    height    = 600,
    resizable = true,
    display   = 1,          -- which monitor (1 = main)
  },
}
