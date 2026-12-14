-- Forge Builder scene (edit in the editor or by hand)
return {
  camera = { position = { 0, 2.2, 7 }, target = { 0, 1, 0 }, fov = 45 },
  sun = { direction = { 0.5, -1, -0.4 }, color = "#fff8f0", intensity = 100000, shadows = true },
  sky = "environment",
  settings = { antialias = "fxaa", shadows = "soft", ssao = true, bloom = 0.05, tonemap = "agx", exposure = 0, fog = false, reflections = false },
  objects = {
    { name = "Ground", type = "plane", size = { 30, 30 }, material = { color = "#3a3f47", roughness = 0.9 } },
    { name = "Pedestal", type = "cylinder", radius = 0.6, height = 0.8, position = { 0, 0.4, 0 }, material = { color = "#d8d8d8", roughness = 0.35 } },
    { name = "Forge Block", type = "box", size = { 0.72, 0.72, 0.72 }, position = { 0, 1.16, 0 }, material = { color = "#d78136", metallic = 0.25, roughness = 0.32 } },
    { name = "Plastic 1", type = "sphere", radius = 0.25, position = { -3.2, 0.25, 0.8 }, material = { color = "#e07a20", roughness = 0.1 } },
    { name = "Plastic 2", type = "sphere", radius = 0.25, position = { -2.6, 0.25, 0.8 }, material = { color = "#e07a20", roughness = 0.3 } },
    { name = "Plastic 3", type = "sphere", radius = 0.25, position = { -2.0, 0.25, 0.8 }, material = { color = "#e07a20", roughness = 0.5 } },
    { name = "Plastic 4", type = "sphere", radius = 0.25, position = { -1.4, 0.25, 0.8 }, material = { color = "#e07a20", roughness = 0.7 } },
    { name = "Plastic 5", type = "sphere", radius = 0.25, position = { -0.8, 0.25, 0.8 }, material = { color = "#e07a20", roughness = 0.9 } },
    { name = "Metal 1", type = "sphere", radius = 0.25, position = { 0.8, 0.25, 0.8 }, material = { color = "#d0d4dc", metallic = 1, roughness = 0.1 } },
    { name = "Metal 2", type = "sphere", radius = 0.25, position = { 1.4, 0.25, 0.8 }, material = { color = "#d0d4dc", metallic = 1, roughness = 0.3 } },
    { name = "Metal 3", type = "sphere", radius = 0.25, position = { 2.0, 0.25, 0.8 }, material = { color = "#d0d4dc", metallic = 1, roughness = 0.5 } },
    { name = "Metal 4", type = "sphere", radius = 0.25, position = { 2.6, 0.25, 0.8 }, material = { color = "#d0d4dc", metallic = 1, roughness = 0.7 } },
    { name = "Metal 5", type = "sphere", radius = 0.25, position = { 3.2, 0.25, 0.8 }, material = { color = "#d0d4dc", metallic = 1, roughness = 0.9 } },
    { name = "Glow ball", type = "sphere", radius = 0.08, position = { 1.8, 1.6, 0.5 }, material = { color = "#ffb060", emissive = "#ffb060", glow = 40 } },
    { name = "Lamp", type = "light", kind = "point", position = { 1.8, 1.6, 0.5 }, color = "#ffb060", intensity = 30000, range = 6 },
  },
}
