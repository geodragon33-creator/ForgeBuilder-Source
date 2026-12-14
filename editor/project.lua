-- Forge Editor: visual scene editor for Forge Builder 3D projects.
-- Started by Forge Hub as:  forge-app run editor -- <project folder> [scene file]
return {
  name     = "Forge Editor",
  version  = "1.0.0",
  main     = "main.lua",
  icon     = "icon.png",
  renderer = "3d",
  fps      = 0,
  window   = { title = "Forge Editor", width = 1600, height = 900, resizable = true, min_width = 1100, min_height = 640 },
}
