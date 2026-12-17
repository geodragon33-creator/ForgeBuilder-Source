# Forge Builder — guide for AI assistants

You are working on a project for **Forge Builder**, a small in-house engine
(C++ core, Lua scripts). Projects are plain text. Read this file before editing.

## If you are connected through MCP (tools: forge_guide, read_file, write_file, test_project, ...)
Use the tools instead of the command line: `list_projects` → `read_file` → `write_file` (always the full file) →
`test_project` (check the log and the screenshot) → repeat. `create_project` starts new ones; `build_exe` makes the .exe.

## How to work on a project
1. Edit `project.lua` (settings) and `main.lua` / other `.lua` files (code).
2. Run it:            `C:\path\to\ForgeBuilder\bin\forge.exe run <project folder>`
   While running, saving any `.lua` file reloads the scripts automatically (F5 also reloads).
3. Check results without a person:
   `forge.exe shot <project folder> <out.png> [--frames 60]` → runs, saves a screenshot, exits.
   Exit code 0 = ran cleanly, 2 = a script error happened.
4. Read the log of the last run: `<project folder>\.forge\log.txt`
   (all `print()` output, errors with stack traces, screenshots saved).
5. Make a shareable .exe: `forge.exe build <project folder>` → `ForgeBuilder\dist\<Name>\`.
   The .exe gets the project's `icon.png`. There is no splash screen.

New project: `forge.exe new <Name> --template app` (or `widget`, `scene3d`, `uidemo`, `audiodemo`).
Forge Hub (`bin\ForgeHub.exe`) does the same with buttons.

## Rules
- Lua 5.4. The whole standard library is available (`string`, `table`, `math`, `io`, `os`).
- Coordinates are pixels, (0,0) = top-left of the window.
- Colours: `(r, g, b[, a])` with values **0–1**, or a hex string `"#rrggbb"` / `"#rrggbbaa"`, or a table `{r,g,b,a}`.
- Paths are relative to the project folder. `"save:file.txt"` = the user's app-data folder (always writable).
- `require("ui")` loads `ui.lua` (or `ui/init.lua`, or `lib/ui.lua`) from the project folder.
- A script error shows an error screen instead of crashing; fix the file and save.
- Keep everything in the project folder. Don't edit the engine (`engine/`) unless asked.

## project.lua
```lua
return {
  name = "My App", version = "1.0.0", main = "main.lua", icon = "icon.png",
  font = "",          -- optional default font file (.ttf); empty = Segoe UI
  fps  = 0,           -- 0 = vsync, or a frame cap like 30
  renderer = "2d",    -- "3d" turns on the realistic 3D renderer (forge.d3)
  backend  = "opengl",-- 3D only: "opengl" or "vulkan"
  window = {
    title = "My App", width = 960, height = 600,
    resizable = true, borderless = false, transparent = false,
    draggable = false,      -- drag the whole window by clicking anywhere (borderless widgets)
    always_on_top = false, skip_taskbar = false, fullscreen = false,
    display = 1,            -- monitor number (1 = main)
    x = nil, y = nil,       -- position on that monitor; nil = centered
    opacity = 1.0, min_width = 0, min_height = 0,
  },
}
```

## Callbacks (define the ones you need)
```lua
function forge.load() end                         -- once, after scripts load (and after each reload)
function forge.update(dt) end                     -- every frame, dt = seconds since last frame
function forge.draw() end                         -- every frame, draw here
function forge.keypressed(key, isRepeat) end      -- key names are lowercase: "a", "space", "return", "escape", "left", "f1", "left shift"
function forge.keyreleased(key) end
function forge.textinput(text) end                -- typed characters (for text boxes)
function forge.mousepressed(x, y, button, clicks) end   -- button 1 = left, 2 = middle, 3 = right
function forge.mousereleased(x, y, button, clicks) end
function forge.mousemoved(x, y, dx, dy) end
function forge.wheel(dx, dy) end
function forge.resize(w, h) end
function forge.focus(hasFocus) end
function forge.filedropped(path) end              -- a file was dragged onto the window
function forge.quit() return false end            -- return true to cancel closing
```

## forge.gfx — drawing
| Function | Notes |
|---|---|
| `clear(color)` | Fill the window. No args = default background. Use `clear(0,0,0,0)` for transparent widgets. |
| `color(color)` → r,g,b,a | Set colour for shapes, text and images. No args = get. |
| `rect(mode, x, y, w, h [, radius])` | mode `"fill"` or `"line"`; radius = rounded corners |
| `circle(mode, x, y, r)` | |
| `line(x1, y1, x2, y2 [, width])` | |
| `polygon(mode, {x1,y1, x2,y2, ...})` | convex shapes |
| `text(str, x, y [, size [, wrapWidth [, align]]])` | align `"left"`, `"center"`, `"right"`; with wrapWidth, aligns inside that width starting at x |
| `measure(str [, size [, wrapWidth]])` → w, h | |
| `font(path [, size])` / `font(nil)` | set current font file / back to default |
| `fontSize(size)` | default text size (16) |
| `image(path, x, y [, w, h [, angle [, alpha]]])` | PNG/JPG/etc., cached; tinted by `color` |
| `imageSize(path)` → w, h | |
| `clip(x, y, w, h)` / `clip()` | restrict drawing to a rectangle / reset |
| `size()` → w, h | drawable size |
| `screenshot([path])` | saves PNG at end of frame (default `.forge/screenshot.png`) |
| `forget(path)` | drop a cached image so a changed file is loaded again |
| `sprite(path, cx, cy, w, h [, angle [, alpha]])` | image centred on cx,cy, turned by angle (radians); negative w/h mirrors it; tinted by `color` |
| `pixelated(bool)` | images drawn after this are scaled without smoothing (pixel art) |
| `triangles({x1,y1, x2,y2, x3,y3, ...} [, {r,g,b,a, ...}])` | filled triangles (any shape), optional colour per point (0-1) |

## forge.window
`getSize()`, `setSize(w,h)`, `getPosition()`, `setPosition(x,y)`, `setTitle(s)`,
`setAlwaysOnTop(bool)`, `setOpacity(0-1)`, `minimize()`, `maximize()`, `restore()`, `focus()`,
`fullscreen(bool)`, `close()`, `cursor(name)` (`"arrow"`, `"hand"`, `"text"`, `"move"`, `"resize_h"`, `"resize_v"`, `"wait"`, `"crosshair"`, `"no"`), `displays()` → `{ {x,y,w,h,name,usable={x,y,w,h}}, ... }` (usable = without the taskbar), `moveToDisplay(index [, x, y])`.

Dragging borderless windows:
`setDraggable(bool)` (whole window), `addDragArea(x,y,w,h)` (e.g. a title strip),
`addNoDragArea(x,y,w,h)` (buttons inside a draggable window), `clearDragAreas()`.
Desktop overlays: `setClickThrough(bool [, keepTaskbar])` (clicks pass to what is underneath; never takes focus; no taskbar button unless keepTaskbar),
`sendToBack()` (behind all windows, just above the desktop), `handle()` (native window handle).
Mouse clicks do not reach the script inside drag areas. A borderless + resizable window
can be resized from its edges (6 px).
Also: `hide()`, `show([focus=true])`, `isVisible()`, `setToolWindow(bool [, noActivate])` (no taskbar button;
noActivate = never takes focus), `popupMenu(items [, screenX, screenY])` → chosen item id or nil (a native menu at the
mouse). Menu items: `{ {id="play", text="Play"}, "-", {id="top", text="On top", checked=true}, {id="x", text="Off", enabled=false}, {text="More", items={...}} }`.

## forge.tray — notification-area icon (Windows)
`show(iconPath, tooltip)` (PNG or ICO), `menu(items)` (shown on right-click; items as for popupMenu), `hide()`,
`events()` → list of `"click"`, `"dblclick"` and the ids of chosen menu items since the last call.

## forge.input
`isKeyDown(name)`, `mouse()` → x, y, `isMouseDown([button])`, `ctrl()`, `shift()`, `alt()`.
What happened **this frame** (no callbacks needed): `pressed(key)` (includes key repeat), `keysPressed()` → list,
`mousePressed([button])`, `mouseReleased([button])`, `wheel()` → dx, dy, `typed()` → text typed this frame.

## forge.time
`now()` seconds since start, `delta()`, `fps()`, `frame()`, `clock([strftime format])` → e.g. `"14:05:09"`.

## forge.fs
`read(path)` → string or nil, `write(path, s)`, `append(path, s)`, `exists(path)`, `mkdir(path)`,
`list([dir])` → `{ {name=..., dir=bool}, ... }`, `info(path)` → `{dir=, size=, modified=}` or nil, `saveDir()`, `projectDir()`.

## forge.sys
`openURL(url)` / `open(pathOrUrl)` (opens files, folders and links with their Windows program),
`getClipboard()`, `setClipboard(s)`, `platform()`, `quit()`,
`spawn({program, arg, ...} [, {output = "file.txt", cwd = "folder"}])` → id (starts a program, no console window),
`status(id)` → `"running"` or `"done", exitCode`, `kill(id)`, `processId(id)` → the Windows process id (console programs never show a window),
`paths()` → `{ root, bin, forge, projects, templates, workspace }` (Forge Builder folders),
`memory()` → `{ total, free, used }` (bytes of RAM), `env(name [, value])` (get/set an environment variable),
`hotkey(name)` → true if registered: a key that works when the app is not focused (`"MediaPlayPause"`, `"MediaNextTrack"`, `"MediaPreviousTrack"`, `"MediaStop"`, `"ctrl+alt+P"`, `"F9"`), `hotkeyEvents()` → names pressed since the last call,
`cursor()` → x, y, leftDown, rightDown (the mouse anywhere on the screen),
`allowForeground()` → lets another app (e.g. another Forge app you just signalled) bring its window to the front with `forge.window.show(true)`; call it from the app the user is using,
`pid()` → this app's process id, `processAlive(pid)`, `windows()` → visible top-level windows `{ {x,y,w,h,class,title,pid,mine}, ... }`.

## forge.web — web pages inside the window (Windows, Microsoft Edge WebView2)
```lua
local view = forge.web.create{ x = 0, y = 0, w = 800, h = 600, url = "https://example.com" }   -- or html = "<html>..."
for _, msg in ipairs(view:messages()) do print(msg) end   -- the page sends: window.ipc.postMessage("text")
view:eval("document.title = 'Hi'")                          -- run JavaScript in the page
```
| Function | Notes |
|---|---|
| `forge.web.available()` → ok, version-or-reason | is the WebView2 Runtime installed (it comes with Windows 10/11) |
| `forge.web.create{...}` → view | options: `x, y, w, h` (default: whole window), `url` or `html`, `background` (`"#rrggbb"`, `"#00000000"` = see-through), `visible`, `devtools`, `contextMenu`, `autoplay` (default true), `args` (extra Chromium switches), `dataDir` (default `save:webview`), `hosts = { ["app.local"] = "C:\\folder" }` (serves a folder as `https://app.local/...`), `allow = { "site.com", ... }` (the page may only go to https pages on these sites and their subdomains), `popups` (`"browser"` = open in the normal browser, default; `"block"`), `downloads` (true; false cancels them) |
| `view:navigate(url)`, `view:html(text)`, `view:eval(js)` | can be called before the page is ready; they run once it is |
| `view:messages()` → list | strings the page posted since the last call (`window.ipc.postMessage` or `window.chrome.webview.postMessage`) |
| `view:bounds([x, y, w, h])`, `view:visible([bool])`, `view:focus()`, `view:url()` | |
| `view:status()` → `"starting"`/`"ready"`/`"failed"`/`"closed"`, error |
| `view:back()`, `view:canGoBack()` | page history |
| `view:loading()` → busy, finishedCount, error | `finishedCount` goes up each time a page finishes; `error` is text when that page failed to load, else nil |
| `view:close()` | pages also close when scripts reload |
A web view is a real child window: it is always drawn on top of `forge.gfx`. Update its bounds in `forge.resize(w, h)`.

## forge.net — TCP connections (non-blocking: check them every frame)
```lua
local server = forge.net.listen(47351)          -- 127.0.0.1 only; listen(port, "0.0.0.0") for the network; port 0 = any free port
local c = server:accept()                       -- a new client or nil
local data = c:receive()                        -- text received so far ("" if none), or nil, "closed"
c:send("hello\n"); c:finish()                   -- finish() closes after everything is sent
local client = forge.net.connect("127.0.0.1", 47360)   -- client:status() == "connected" when ready
```
Connection: `status()` → `"connecting"`/`"connected"`/`"closed"`/`"error"`, reason; `send(text)`; `sendFile(path [, offset [, length]])`
(streams big files without loading them); `receive([max])`; `pending()` → bytes not sent yet; `finish()`; `close()`; `address()`.
Server: `accept()`, `port()`, `close()`. Everything closes when scripts reload.

## Other
`forge.log(...)` / `print(...)` → log file and console. `forge.version` = engine version.


## 3D (projects with `renderer = "3d"`)
Realistic physically based rendering (Google Filament): image-based lighting, sun with shadows,
ambient occlusion, bloom, tone mapping. Units are **meters**, **Y is up**, rotations in **degrees**.
All `forge.gfx` 2D drawing still works and is drawn on top of the 3D scene (HUD, menus, text).
In 3D, `forge.gfx.clear(color)` sets a plain sky colour instead of filling the screen.

### Objects
```lua
local d3 = forge.d3
local m = d3.model("models/thing.glb")       -- glTF 2.0 (.glb or .gltf) - export from Blender as glTF
local b = d3.box(w, h, d)                    -- primitives (centered on their position)
local s = d3.sphere(radius [, segments])
local p = d3.plane(width, depth)             -- flat, facing up
local c = d3.cylinder(radius, height [, segments])
```
Every object has these methods (setters return the object, so calls can be chained):
| Method | Notes |
|---|---|
| `:position(x, y, z)` / `:position()` → x, y, z | |
| `:rotation(x, y, z)` / `:rotation()` | degrees; y = turn left/right |
| `:scale(s)` or `:scale(x, y, z)` | |
| `:move(dx, dy, dz)`, `:rotate(dx, dy, dz)` | relative |
| `:material{ color=, metallic=0..1, roughness=0..1, emissive=color, glow=number }` | on models it tints every part |
| `:visible(bool)`, `:remove()` | |
| `:shadows(cast [, receive])` | turn shadows on/off for this object (or whether a light casts them) |
| `:pickable(bool)` | false = `d3.pick` ignores it |
| `:bounds()` → minx, miny, minz, maxx, maxy, maxz | local size before position/scale |
| `:animations()` → `{ {name=, duration=}, ... }` | models only |
| `:play(indexOrName [, {loop=true, speed=1}])`, `:stop()` | models only |

### Lights, camera, sky, quality
```lua
d3.camera{ position = {0, 2, 6}, target = {0, 0.5, 0}, fov = 50, near = 0.05, far = 2000 }
d3.sun{ direction = {0.4, -1, -0.6}, intensity = 100000, color = "#fff8f0", shadows = true }  -- d3.sun(false) removes it
local l = d3.light("point", { color = "#ffb060", intensity = 30000, range = 6, shadows = false })  -- or "spot" with cone = degrees
l:position(1, 2, 0)                    -- lights are objects too; :light{ color=, intensity=, range= } changes them
d3.sky("#87b5e8")                      -- plain colour background, or d3.sky("environment") for the default
d3.environment("sky_ibl.ktx", "sky_skybox.ktx", 30000)   -- custom lighting made with cmgen (thirdparty/filament/bin/cmgen.exe)
d3.settings{
  antialias = "fxaa",        -- "fxaa", "msaa", "taa", "none"
  shadows   = "pcf",         -- "pcf", "soft", "vsm", "off"
  ssao      = true,          -- ambient occlusion (contact shadows)
  bloom     = 0.05,          -- glow strength, or false
  reflections = false,       -- screen-space reflections
  fog       = { density = 0.05, color = "#cfd8e0", height = 0, falloff = 1 },   -- or false
  tonemap   = "agx",         -- "agx", "aces", "filmic", "neutral", "linear"
  exposure  = 0,             -- brightness in stops (+1 = twice as bright)
  contrast  = 1, saturation = 1,
}
```
Light units are physical: sun ~100000 lux, indoor point lights 10000-100000.
Emissive surfaces need a large `glow` (10-100) to be visible next to the sun.
Saving a script resets the scene and runs `forge.load()` again, so build the scene in `forge.load()`.

### Picking and screen positions
`d3.pick(screenX, screenY)` → the object under the mouse (and its distance), or nil.
`d3.project(x, y, z)` → screenX, screenY, inFront. `d3.ray(screenX, screenY)` → origin xyz, direction xyz.
`d3.viewport(x, y, w, h)` draws 3D only in part of the window (`d3.viewport()` = whole window).
`d3.grid(extent, step)` adds a flat helper grid on the ground (no shadows, not pickable) - used by the editor.

### Scene files (made with Forge Editor): `local scene = require("forge.scene")`
Scenes live in `scenes/*.scene.lua` - a plain Lua table, editable by hand or in Forge Editor
(Forge Hub → select a 3D project → **Edit scene**).
```lua
local scene = require("forge.scene")
local objects = scene.load("scenes/main.scene.lua")   -- builds camera, sun, sky, settings and all objects
objects["Helmet"]:rotate(0, 1, 0)                     -- objects by their name in the editor
```
File format:
```lua
return {
  camera   = { position = {0, 2, 6}, target = {0, 0.5, 0}, fov = 50 },
  sun      = { direction = {0.4, -1, -0.6}, intensity = 100000, color = "#fff8f0", shadows = true },  -- or false
  sky      = "environment",          -- or "#87b5e8"
  settings = { shadows = "soft", ssao = true, bloom = 0.05, tonemap = "agx", exposure = 0, fog = false },
  objects  = {
    { name = "Crate", type = "box", size = {1, 1, 1}, position = {0, 0.5, 0}, rotation = {0, 45, 0}, scale = {1, 1, 1},
      material = { color = "#e07a20", metallic = 0, roughness = 0.4 } },
    -- type "sphere" (radius), "plane" (size = {w, d}), "cylinder" (radius, height),
    -- "model" (path = "models/x.glb"), "light" (kind = "point"/"spot", color, intensity, range, cone, shadows)
  },
}
```
Other functions: `scene.read(path)` → table, `scene.build(doc)`, `scene.save(path, doc)`, `scene.createObject(node)`.


## UI kit: `local ui = require("forge.ui")`
Immediate mode: call the widget functions every frame inside `forge.draw()`, between `ui.begin()` and
`ui.finish()`. Input is read automatically. Widgets that edit a value take **a table and a key**, change
`t[key]` directly, and return `true` on the frame it changed. Any `x, y, w, h` can also be given as one
rectangle table `{x, y, w, h}` - that is what the layout helper returns.

```lua
local ui = require("forge.ui")
local s = { volume = 0.5, name = "", sound = true, city = "Boston", pick = 1, tab = 1 }

function forge.draw()
  ui.begin()
  forge.gfx.clear(ui.theme.bg)
  local L = ui.stack(20, 20, 300, 10)            -- vertical layout: x, y, width, gap
  if ui.button("Save", L:next(36), { style = "primary" }) then save() end
  ui.slider(s, "volume", 0, 1, L:next(28))
  ui.textbox(s, "name", L:next(36), { placeholder = "Your name" })
  local left, right = L:row(2, 32)                -- split a line into equal parts
  ui.checkbox(s, "sound", "Sound", left)
  ui.dropdown(s, "city", { "Boston", "Denver" }, right)
  ui.finish()
end
```

| Widget | Returns |
|---|---|
| `ui.button(label, rect, {style="normal"/"primary"/"ghost"/"danger", disabled, tooltip})` | clicked |
| `ui.checkbox(t, key, label, rect)` / `ui.toggle(t, key, label, rect)` | changed |
| `ui.radio(t, key, value, label, rect)` | changed (t[key] = value) |
| `ui.slider(t, key, min, max, rect, {step, format="%d", showValue})` | changed |
| `ui.number(t, key, rect, {step, min, max, format, label})` | changed (drag or arrows; Shift = x10) |
| `ui.textbox(t, key, rect, {placeholder, password, maxLength})` | changed, submitted (Enter) |
| `ui.dropdown(t, key, options, rect)` | changed. options: `{"A","B"}` or `{ {value=1, label="One"}, ... }` |
| `ui.tabs(t, key, names, rect)` | changed (t[key] = tab number) |
| `ui.list(t, key, items, rect, {itemHeight, draw=function(item,x,y,w,h,selected,hover)})` | changed (t[key] = index); scrolls |
| `ui.progress(0..1, rect, {label, color})` | - |
| `ui.label(text, rect, {size, color, align})`, `ui.text(text, x, y, {size, color, wrap, align})` | - |
| `ui.panel(rect, {title, color, border, padding})` | inner x, y, w, h |
| `ui.image(path, rect, {fit="contain"/"cover"/"stretch", alpha})`, `ui.separator(x, y, w)` | - |
| `ui.beginScroll(id, rect)` → contentY ... `ui.endScroll(contentHeight)` | scrollable area |
| `ui.beginDialog(title, w, h)` → x, y, w, h, closed ... `ui.endDialog()` | modal; Esc/x closes |
| `ui.stack(x, y, w, gap)` → `:next(h)`, `:row(n, h)`, `:space(h)` | layout helper |
| `ui.hover(x, y, w, h)`, `ui.typing()` (a text box has focus), `ui.setTheme{accent = "#33aaff", ...}` | |

Theme colours: `ui.theme.bg, panel, field, control, hover, line, text, dim, accent, accent2, danger, good`.


## Audio: `forge.audio`
Plays WAV, OGG, MP3 and FLAC files (paths relative to the project, e.g. `"sounds/coin.wav"`).
```lua
forge.audio.play("sounds/coin.wav")                                  -- sound effect, returns an id
local id = forge.audio.play("sounds/engine.ogg", { loop = true, volume = 0.5, pitch = 1.2, pan = -0.5 })
forge.audio.music("music/theme.ogg", { fade = 2 })                   -- background music; crossfades from the old one
forge.audio.stopMusic(1.5)                                           -- fade out over 1.5 s
forge.audio.tone(440, 0.2)                                           -- a beep, no file needed
```
| Function | Notes |
|---|---|
| `play(path [, opts])` → id | opts: `volume` (0-1+), `pitch` (1 = normal), `pan` (-1 left .. 1 right), `loop`, `fade` (fade-in seconds), `group` (default `"sfx"`), `at = {x, y, z}` (3D position), `stream` (true for long files) |
| `music(path [, {volume, fade = 1, loop = true}])` → id | group `"music"`; `music(nil)` stops |
| `stop(id [, fadeSeconds])`, `stopAll([fade])`, `stopMusic([fade])`, `pause(id)`, `resume(id)`, `isPlaying(id)` | |
| `setVolume(id, v)`, `setPitch(id, r)`, `setPan(id, p)`, `move(id, x, y, z)` | change a playing sound |
| `volume([v])` master, `groupVolume(name [, v])` (e.g. `"sfx"`, `"music"`) | returns current value |
| `duration(path)` → seconds | |
In 3D projects, sounds with `at = {x, y, z}` (world position) are heard from that spot relative to the camera,
and stay in place as the camera moves. Sounds stop when scripts reload.

## Not available yet (planned)
Physics, 2D scene editing. Don't invent functions that are not listed here;
if something is missing, say so and suggest adding it to the engine.
