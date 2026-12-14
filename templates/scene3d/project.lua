-- Project settings for a 3D Forge Builder project.
return {
  name     = "{{NAME}}",
  version  = "1.0.0",
  main     = "main.lua",
  icon     = "icon.png",
  renderer = "3d",          -- turns on the realistic 3D renderer
  backend  = "opengl",      -- or "vulkan"
  fps      = 0,             -- 0 = match the monitor

  window = {
    title     = "{{NAME}}",
    width     = 1280,
    height    = 720,
    resizable = true,
    display   = 1,
  },
}
