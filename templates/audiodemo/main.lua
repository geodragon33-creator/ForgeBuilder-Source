-- {{NAME}} - sound effects and music with forge.audio
local ui = require("forge.ui")
local T = ui.theme

local s = { master = 0.8, sfx = 1.0, music = 0.6, pitch = 1.0, pan = 0.0 }
local log = "Click a sound."

function forge.load()
  forge.audio.volume(s.master)
  forge.audio.groupVolume("sfx", s.sfx)
  forge.audio.groupVolume("music", s.music)
end

local function playSfx(file)
  forge.audio.play("sounds/" .. file, { pitch = s.pitch, pan = s.pan })
  log = "Played " .. file
end

function forge.draw()
  local w, h = forge.gfx.size()
  ui.begin()
  forge.gfx.clear(T.bg)
  ui.label("{{NAME}}", 24, 16, 400, 30, { size = 22 })
  ui.label("forge.audio - WAV, OGG, MP3 and FLAC", 24, 44, 400, 20, { size = 13, color = T.dim })

  -- sound effects
  local x, y, cw = ui.panel(24, 80, (w - 72) / 2, h - 140, { title = "SOUND EFFECTS" })
  local L = ui.stack(x, y, cw, 10)
  if ui.button("Click", L:next(40)) then playSfx("click.wav") end
  if ui.button("Coin", L:next(40)) then playSfx("coin.wav") end
  if ui.button("Laser", L:next(40)) then playSfx("laser.wav") end
  if ui.button("Beep (no file)", L:next(40), { style = "ghost" }) then forge.audio.tone(660, 0.15, 0.3); log = "forge.audio.tone(660, 0.15)" end
  L:space(6)
  ui.label("Pitch", L:next(16), { size = 12, color = T.dim })
  ui.slider(s, "pitch", 0.5, 2.0, L:next(26), { step = 0.05, format = "%.2fx" })
  ui.label("Pan (left / right)", L:next(16), { size = 12, color = T.dim })
  ui.slider(s, "pan", -1, 1, L:next(26), { step = 0.1, format = "%.1f" })

  -- music and volume
  x, y, cw = ui.panel(48 + (w - 72) / 2, 80, (w - 72) / 2, h - 140, { title = "MUSIC & VOLUME" })
  L = ui.stack(x, y, cw, 10)
  local a, b = L:row(2, 40)
  if ui.button("Play music", a, { style = "primary" }) then forge.audio.music("sounds/music_loop.wav", { fade = 1.5 }); log = "Music fading in" end
  if ui.button("Stop music", b) then forge.audio.stopMusic(1.5); log = "Music fading out" end
  L:space(6)
  ui.label("Master volume", L:next(16), { size = 12, color = T.dim })
  if ui.slider(s, "master", 0, 1, L:next(26), { format = "%.2f" }) then forge.audio.volume(s.master) end
  ui.label("Effects volume", L:next(16), { size = 12, color = T.dim })
  if ui.slider(s, "sfx", 0, 1, L:next(26), { format = "%.2f" }) then forge.audio.groupVolume("sfx", s.sfx) end
  ui.label("Music volume", L:next(16), { size = 12, color = T.dim })
  if ui.slider(s, "music", 0, 1, L:next(26), { format = "%.2f" }) then forge.audio.groupVolume("music", s.music) end

  forge.gfx.color(T.panel); forge.gfx.rect("fill", 0, h - 40, w, 40)
  ui.label(log, 24, h - 40, w - 48, 40, { size = 13, color = T.dim })
  ui.finish()
end
