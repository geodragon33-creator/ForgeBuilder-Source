-- Forge Hub - lists, runs and builds Forge Builder projects (and shows your other projects)
local ui = require("ui")
local T = ui.theme
local ask = require("ask_forge")
local packageProject = require("package_project")
local sidebar = require("project_list").new()
local P = forge.sys.paths()
local HUB = forge.fs.projectDir()

local projects, others = {}, {}
local selected = nil

local console = { title = "Output", lines = { "Welcome to Forge Hub." } }
local jobs, editors, buildResults = {}, {}, {}
local diagEditors, diagCache = {}, {}   -- project dir -> editor id; console line -> file/line
local openDiagnostic
local dialog = nil          -- new-project dialog state
local status = ""
local tailTimer = 0

local TEMPLATES = {
  { id = "app",     name = "App",      desc = "A normal window with buttons and text." },
  { id = "widget",  name = "Widget",   desc = "A see-through desktop widget you can drag around." },
  { id = "scene3d", name = "3D Scene", desc = "Realistic 3D with models, lights and shadows." },
  { id = "uidemo",  name = "UI Demo",  desc = "Every widget in the UI kit, ready to copy." },
  { id = "audiodemo", name = "Audio Demo", desc = "Sound effects, music and volume sliders." },
}

-- ---------------------------------------------------------------- helpers
local function join(a, b) return (a:gsub("[\\/]+$", "")) .. "\\" .. b end
local function baseName(p) return p:match("([^\\/]+)[\\/]*$") or p end

local function splitLines(text, maxLines)
  local lines = {}
  for line in (text or ""):gsub("\r", ""):gmatch("([^\n]*)\n?") do lines[#lines + 1] = line end
  while #lines > 0 and lines[#lines] == "" do lines[#lines] = nil end
  if maxLines and #lines > maxLines then
    local cut = {}
    for i = #lines - maxLines + 1, #lines do cut[#cut + 1] = lines[i] end
    lines = cut
  end
  return lines
end

local function setConsole(title, text, project)
  console.title, console.project, console.scroll = title, project and project.dir, 0
  diagCache = {}
  console.lines = type(text) == "table" and text or splitLines(text, 200)
  if #console.lines == 0 then console.lines = { "(empty)" } end
end

local function readProjectLua(dir)
  local src = forge.fs.read(join(dir, "project.lua"))
  if not src then return nil end
  src = src:gsub("^\239\187\191", ""):gsub("^#[^\n]*", "", 1)   -- same rules as the engine
  local chunk = load(src, "project.lua", "t", {})
  if not chunk then return nil end
  local ok, cfg = pcall(chunk)
  if ok and type(cfg) == "table" then return cfg end
end

local function kindOf(cfg)
  if cfg.renderer == "3d" then return "3D Scene" end
  local w = cfg.window or {}
  if w.borderless or w.transparent then return "Widget" end
  return "App"
end

local function readGodot(dir)
  local src = forge.fs.read(join(dir, "project.godot"))
  if not src then return nil end
  local name = src:match('config/name="([^"]*)"') or baseName(dir)
  local icon = src:match('config/icon="res://([^"]*)"')
  if icon then icon = join(dir, (icon:gsub("/", "\\"))) end
  return name, icon
end

-- ---------------------------------------------------------------- scanning
local function scan()
  local keep = selected and selected.dir
  projects, others = {}, {}
  local seen = {}
  local function addForge(dir)
    if seen[dir:lower()] then return end
    local cfg = readProjectLua(dir)
    if not cfg then
      if not forge.fs.exists(join(dir, "project.lua")) then return end
      cfg = { name=baseName(dir), invalid=true }
    end
    seen[dir:lower()] = true
    local icon = join(dir, cfg.icon or "icon.png")
    projects[#projects + 1] = {
      name = cfg.name or baseName(dir), dir = dir, cfg = cfg, kind = kindOf(cfg),
      engine = "forge", icon = forge.fs.exists(icon) and icon or nil,
    }
  end
  for _, e in ipairs(forge.fs.list(P.projects)) do
    if e.dir and e.name:sub(1, 1) ~= "." then addForge(join(P.projects, e.name)) end
  end
  local workspace = forge.fs.exists(join(P.root, "PORTABLE")) and {} or forge.fs.list(P.workspace)
  for _, e in ipairs(workspace) do
    local first = e.name:sub(1, 1)
    if e.dir and first ~= "." and first ~= "_" and first ~= "$" and e.name ~= "ForgeBuilder" then
      local dir = join(P.workspace, e.name)
      if forge.fs.exists(join(dir, "project.lua")) then
        addForge(dir)
      elseif forge.fs.exists(join(dir, "project.godot")) then
        local name, icon = readGodot(dir)
        others[#others + 1] = { name = name, dir = dir, kind = "Godot", engine = "godot",
                                icon = icon and forge.fs.exists(icon) and icon or nil }
      else
        -- a folder of Forge projects (e.g. ForgeWidgets\WidgetBar)?
        local found = false
        for _, sub in ipairs(forge.fs.list(dir)) do
          if sub.dir and forge.fs.exists(join(join(dir, sub.name), "project.lua")) then
            addForge(join(dir, sub.name)); found = true
          end
        end
        if not found then
          others[#others + 1] = { name = e.name, dir = dir, kind = "Folder", engine = "folder" }
        end
      end
    end
  end
  local byName = function(a, b) return a.name:lower() < b.name:lower() end
  table.sort(projects, byName)
  table.sort(others, byName)
  selected = nil
  for _, list in ipairs({ projects, others }) do
    for _, p in ipairs(list) do if p.dir == keep then selected = p end end
  end
  selected = selected or sidebar:restore(projects,others) or projects[1] or others[1]
end

-- ---------------------------------------------------------------- background jobs
local function jobRunning(kind, p)
  for _, j in ipairs(jobs) do
    if j.kind == kind and (not p or (j.project and j.project.dir == p.dir)) then return true end
  end
  return false
end

local function startJob(kind, args, p, onDone, capture)
  -- One reusable output file per job type and project, so old job files don't pile up.
  -- (A job of the same type for the same project never runs twice at once.)
  local out
  if capture then
    local sum = 5381
    local key = p and p.dir:lower() or "general"
    for i = 1, #key do sum = (sum * 33 + key:byte(i)) % 4294967296 end
    out = join(HUB, (".forge\\job-%s-%08x.txt"):format((kind:gsub("[^%w]", "")), sum))
  end
  local id, err = forge.sys.spawn(args, { output = out })
  if not id then
    setConsole("Error", "Could not start " .. args[1] .. "\n" .. tostring(err))
    return
  end
  jobs[#jobs + 1] = { id = id, kind = kind, project = p, out = out, onDone = onDone }
  status = kind .. ": " .. (p and p.name or "") .. " ..."
  return id
end

local function updateJobs(dt)
  tailTimer = tailTimer + dt
  local tail = tailTimer > 0.4
  if tail then tailTimer = 0 end
  for i = #jobs, 1, -1 do
    local j = jobs[i]
    local st, code = forge.sys.status(j.id)
    if st == "done" then
      table.remove(jobs, i)
      local text = j.out and forge.fs.read(j.out) or ""
      if j.onDone then j.onDone(code, text) end
      if #jobs == 0 then status = "" end
    elseif tail and j.out then
      if not j.project or (selected and selected.dir==j.project.dir) then
        local label = j.kind .. " (running)"
        local text = forge.fs.read(j.out) or ""
        if console.title ~= label or console.project ~= (j.project and j.project.dir) then
          setConsole(label, text, j.project)
        elseif text ~= "" then
          -- keep showing new output while the job runs, without jumping the scroll position
          local lines = splitLines(text, 200)
          if #lines > 0 then console.lines = lines end
        end
      end
    end
  end
end

local function previewPath(p) return join(p.dir, ".forge\\preview.png") end
local function distPath(p)
  local safe = (p.name:gsub("[^%w%s%-_]", "")):gsub("%s+$", "")
  return join(join(P.root, "dist"), safe ~= "" and safe or "App")
end

local function showLog(p)
  local log = forge.fs.read(join(p.dir, ".forge\\log.txt"))
  setConsole("Last run log - " .. p.name, log or "This project has not been run yet.",p)
end

local actions = {}
function actions.run(p)
  startJob("Run", { P.forge, "run", p.dir }, p, function() showLog(p) end, false)
  setConsole("Run - " .. p.name, "Running... close the app window to see its log here.\nTip: save a .lua file while it runs and it reloads by itself.")
end
function actions.edit(p)
  startJob("Editor", { P.forge, "run", join(P.root, "editor"), "--", p.dir }, p, function() end, false)
  setConsole("Editor - " .. p.name, "Forge Editor is open. Scenes save to " .. join(p.dir, "scenes\\main.scene.lua"))
end
function actions.scripts(p)
  startJob("Script Editor",{P.forge,"run",join(P.root,"editor"),"--",p.dir,"--scripts"},p,function() end,false)
  setConsole("Scripts - "..p.name,"Forge Script Editor is open. Edit your source and save with Ctrl+S.")
end
local function diagnostic(p, text)
  local cacheKey = p.dir .. "\0" .. text
  local hit = diagCache[cacheKey]
  if hit ~= nil then
    if hit then return hit[1], hit[2] end
    return
  end
  local file, line = (function()
  local body=text:match("^ERROR:%s*(.*)") or text:match("^%b[]%s+ERROR:%s*(.*)")
  if not body then return end
  local file,line=body:match("^(.-):(%d+):")
  if not file or not file:lower():match("%.lua$") then return end
  file=file:gsub("/","\\")
  if file:match("^[\\]") or file:find("[:%z\1-\31]") then return end
  for part in file:gmatch("[^\\]+") do if part:match("[%. ]$") then return end end
  local info=forge.fs.info(join(p.dir,file))
  if info and not info.dir then return file,line end
  end)()
  diagCache[cacheKey] = file and { file, line } or false
  return file, line
end
function actions.build(p)
  local id=startJob("Build", { P.forge, "build", p.dir }, p, function(code, text)
    local title=code == 0 and ("Build finished - " .. p.name) or ("Build failed - " .. p.name)
    if code ~= 0 then
      local result={title=title,text=text}
      for _,ln in ipairs(splitLines(text)) do
        local file,line=diagnostic(p,ln)
        if file then result.file,result.line=file,line; break end
      end
      buildResults[p.dir]=result
    end
    if selected and selected.dir==p.dir then setConsole(title,text,p) end
  end, true)
  if id then
    buildResults[p.dir]=nil
    setConsole("Build (running)","Checking project files before export...",p)
  end
end
function actions.snapshot(p)
  startJob("Snapshot", { P.forge, "shot", p.dir, previewPath(p), "--frames", "45" }, p, function(code, text)
    forge.gfx.forget(previewPath(p))
    setConsole(code == 0 and "Snapshot taken" or "Snapshot - script error", text)
  end, true)
end
function actions.create(name, templ)
  startJob("New project", { P.forge, "new", name, "--template", templ }, nil, function(code, text)
    setConsole(code == 0 and "Project created" or "Could not create project", text)
    scan()
    for _, p in ipairs(projects) do if p.name == name then selected = sidebar:remember(p) end end
  end, true)
end
local function openFolder(dir) forge.sys.open(dir) end
local function openCode(dir) forge.sys.open("vscode://file/" .. dir:gsub("\\", "/")) end

local function startJobCleanup(id)
  editors[#editors+1] = id
end

local function editorFor(p)
  local id = diagEditors[p.dir]
  if id and forge.sys.status(id) ~= "done" then return true end
  for _, j in ipairs(jobs) do
    if (j.kind == "Script Editor" or j.kind == "Editor") and j.project and j.project.dir == p.dir then return true end
  end
  return false
end

openDiagnostic = function(p,file,line)
  if editorFor(p) then
    -- An editor for this project is already open: ask it to jump instead of opening another window.
    local request = file .. "\n" .. tostring(line) .. "\n" .. tostring(os.time()) .. "-" .. tostring(os.clock())
    if forge.sys.allowForeground then forge.sys.allowForeground() end   -- let the editor come to the front
    if forge.fs.write(join(p.dir, ".forge\\editor-goto.txt"), request) then
      status = "Showing " .. file .. ":" .. tostring(line) .. " in the open editor"
      return
    end
  end
  local args={P.forge,"run",join(P.root,"editor"),"--",p.dir,"--scripts",file,tostring(line)}
  local id,err=forge.sys.spawn(args)
  if id then startJobCleanup(id); diagEditors[p.dir]=id
  else setConsole("Could not open Script Editor",tostring(err),p) end
end

local function editSource(p)
  if not p or p.engine~="forge" then return "Select a Forge project first." end
  local main=p.cfg and p.cfg.main or "main.lua"
  local file
  if type(main)=="string" and main~="" and not main:find("[:%z\1-\31]") and not main:match("^[\\/]") then
    local safe=true
    for part in main:gmatch("[^\\/]+") do
      if part==".." or (part~="." and part:match("[%. ]$")) then safe=false end
    end
    if safe then
      local full=join(p.dir,main)
      local info=forge.fs.info(full)
      if info and not info.dir then file=full end
    end
  end
  local candidates = {
    {"USERPROFILE", "AppData\\Local\\Programs\\Microsoft VS Code\\Code.exe"},
    {"LOCALAPPDATA", "Programs\\Microsoft VS Code\\Code.exe"},
    {"ProgramFiles", "Microsoft VS Code\\Code.exe"},
    {"ProgramFiles(x86)", "Microsoft VS Code\\Code.exe"},
  }
  local sent=false
  for _, candidate in ipairs(candidates) do
    local base=forge.sys.env(candidate[1])
    if base and base~="" then
      local exe=join(base,candidate[2])
      if forge.fs.exists(exe) then
        local args={exe,p.dir}
        if file then args[#args+1]=file end
        local id=forge.sys.spawn(args)
        if id then startJobCleanup(id); sent=true; break end
      end
    end
  end
  local message
  if not sent then
    local uri=(file or p.dir):gsub("\\","/"):gsub("([^%w%-%._~/:])",function(ch) return ("%%%02X"):format(ch:byte()) end)
    sent=forge.sys.open("vscode://file/"..uri)
  end
  if sent then
    message=file and ("Opened in VS Code: "..main) or "Opened the source folder in VS Code. Check the Main script path in project.lua."
  else
    local opened=forge.sys.open(p.dir)
    message=opened and "VS Code was not found. Open a Lua file from the source folder in your editor." or "Could not open the editor. Use Folder to find the project source."
  end
  setConsole("Edit source - "..p.name,message.."\nSave changes and use Build .exe when you want a new build.")
  return message
end

-- ---------------------------------------------------------------- forge callbacks
function forge.load()
  sidebar:load()
  scan()
end

function forge.focus(has)
  if not has then return end
  if #jobs>0 then return end
  scan()
end

function forge.update(dt)
  updateJobs(dt)
  for i=#editors,1,-1 do if forge.sys.status(editors[i])=="done" then table.remove(editors,i) end end
  ask.update()
  packageProject.update()
end

function forge.mousepressed(x,y,b)
  if b==1 and not ask.open and not dialog then sidebar:moveFocus(x,y) end
  ui.mousepressed(x,y,b)
end
function forge.wheel(dx, dy) ui.wheel(dx, dy) end

function forge.textinput(t)
  if packageProject.open then return end
  if ask.open then ask.input(t); return end
  if dialog then
    if dialog.name.focus and #dialog.name.text<40 and t:match("^[%w %-_]+$") then dialog.name.text=dialog.name.text..t end
    return
  end
  sidebar:input(t)
end

function forge.keypressed(key)
  if packageProject.open then packageProject.key(key); return end
  if ask.open then ask.key(key,selected); return end
  if dialog then
    if key == "backspace" then dialog.name.text = dialog.name.text:sub(1, -2)
    elseif key == "escape" then dialog = nil
    elseif key == "return" and dialog.name.text:match("%S") then
      actions.create(dialog.name.text:gsub("^%s+", ""):gsub("%s+$", ""), dialog.template)
      dialog = nil
    end
    return
  end
  selected=sidebar:key(key,projects,others) or selected
end

-- ---------------------------------------------------------------- drawing
local function drawIcon(path, x, y, size, fallbackColor, letter)
  if path and forge.gfx.imageSize(path) then
    forge.gfx.color(1, 1, 1, 1)
    forge.gfx.image(path, x, y, size, size)
  else
    forge.gfx.color(fallbackColor or T.panel2)
    forge.gfx.rect("fill", x, y, size, size, 8)
    ui.label(letter or "?", x, y, size, size, size * 0.5, T.dim, "center")
  end
end

local function drawTopBar(w)
  ui.panel(0, 0, w, 60, T.panel, 0)
  forge.gfx.color(1, 1, 1, 1)
  forge.gfx.image("icon.png", 16, 12, 36, 36)
  ui.label("Forge Builder", 62, 8, 300, 26, 20, T.text)
  ui.label("Hub  -  engine " .. forge.version, 62, 32, 300, 20, 13, T.dim)
  if ui.button("+  New project", w - 176, 12, 160, 36, "primary") then
    dialog = { name = { text = "", focus = true }, template = "app" }
  end
  if ui.button("Ask Forge", w - 401, 12, 108, 36, "ghost") then ask.show(selected) end
  if ui.button("Refresh", w - 280, 12, 92, 36, "ghost") then scan() end
end

local function drawDetails(x, y, w, h)
  local p = selected
  if not p then
    ui.label("Select a project on the left.", x, y, w, 40, 16, T.dim, "center")
    return
  end
  drawIcon(p.icon, x, y, 64, T.panel2, p.name:sub(1, 1):upper())
  forge.gfx.clip(x+80,y+2,w-205,34)
  ui.label(p.name,x+80,y+2,w-205,34,26,T.text)
  forge.gfx.clip()
  local pinned=sidebar:isPinned(p)
  if ui.button(pinned and "Unpin project" or "Pin project",x+w-121,y+3,121,32,pinned and "normal" or "ghost") then
    sidebar:togglePin(p)
  end
  ui.label(p.kind .. "   " .. p.dir, x + 80, y + 38, w - 80, 22, 13, T.dim)

  local by = y + 84
  local bx = x
  local function btn(text, style, fn, width, disabled)
    width = width or 128
    if ui.button(text, bx, by, width, 38, style, disabled) then fn() end
    bx = bx + width + 10
  end
  if p.engine == "forge" then
    btn("Edit Source", "normal", function() editSource(p) end, 122)
    btn(jobRunning("Run", p) and "Running..." or "Run", "primary", function() actions.run(p) end, 102, jobRunning("Run", p))
    btn(jobRunning("Build", p) and "Building..." or "Build .exe", "normal", function() actions.build(p) end, 128, jobRunning("Build", p))
    if p.cfg and p.cfg.renderer == "3d" then
      btn("Edit scene", "normal", function() actions.edit(p) end, 116, jobRunning("Editor", p))
    end
    bx, by = x, by + 44
    btn("Snapshot", "normal", function() actions.snapshot(p) end, 110, jobRunning("Snapshot", p))
    btn("Log", "ghost", function() showLog(p) end, 70)
    btn("Folder", "ghost", function() openFolder(p.dir) end, 90)
    btn("Script Editor","normal",function() actions.scripts(p) end,114,jobRunning("Script Editor",p))
    btn("Export ZIP","normal",function() packageProject.show(p) end,102)
    local result=buildResults[p.dir]
    if result then
      local caption=result.file and ("Build failed: "..result.file..":"..result.line.."  |  Open error") or "Build failed  |  Show details"
      if ui.button(caption,x,by+40,w,27,"danger") then
        setConsole(result.title,result.text,p)
        if result.file then openDiagnostic(p,result.file,result.line) end
      end
    else
      ui.label("Edit the source, then use Build .exe to make a new build.",x,by+40,w,20,13,T.dim)
    end
  elseif p.engine == "godot" then
    btn("Open in Godot", "primary", function() forge.sys.open(join(p.dir, "project.godot")) end, 150)
    btn("Folder", "ghost", function() openFolder(p.dir) end, 90)
    btn("VS Code", "ghost", function() openCode(p.dir) end, 96)
  else
    btn("Open folder", "primary", function() openFolder(p.dir) end, 130)
    btn("VS Code", "ghost", function() openCode(p.dir) end, 96)
  end

  -- preview + facts
  local py = by + (p.engine=="forge" and 70 or 58)
  local pw = math.min(480, w * 0.55)
  local ph = math.max(90,math.min(math.floor(pw * 9 / 16),y+h-py-112))
  ui.panel(x, py, pw, ph, T.bg, 10)
  if p.engine == "forge" then
    local prev = previewPath(p)
    local iw, ih = forge.gfx.imageSize(prev)
    if iw then
      local s = math.min(pw / iw, ph / ih)
      forge.gfx.color(1, 1, 1, 1)
      forge.gfx.image(prev, x + (pw - iw * s) / 2, py + (ph - ih * s) / 2, iw * s, ih * s)
    else
      ui.label("No preview yet - click Snapshot.", x, py, pw, ph, 14, T.dim, "center")
    end
    local fx = x + pw + 24
    local c = p.cfg or {}
    local win = c.window or {}
    local facts = {
      { "Version", c.version or "-" },
      { "Window", (win.width or 960) .. " x " .. (win.height or 540) },
      { "Renderer", c.renderer == "3d" and ("3D (" .. (c.backend or "opengl") .. ")") or "2D" },
      { "Main script", c.main or "main.lua" },
      { "Frame cap", (c.fps and c.fps > 0) and (c.fps .. " fps") or "monitor" },
    }
    if win.borderless or win.transparent then facts[#facts + 1] = { "Style", "borderless widget" } end
    for i, f in ipairs(facts) do
      ui.label(f[1], fx, py + (i - 1) * 30, 110, 26, 13, T.dim)
      ui.label(f[2], fx + 110, py + (i - 1) * 30, w - pw - 140, 26, 14, T.text)
    end
    if forge.fs.exists(distPath(p)) then
      if ui.button("Open built app folder", fx, py + #facts * 30 + 12, 200, 34, "ghost") then openFolder(distPath(p)) end
    end
  else
    ui.label(p.engine == "godot" and "Godot project" or "Folder", x, py, pw, ph, 15, T.dim, "center")
  end

  -- console
  local cy = py + ph + 20
  local ch = y + h - cy
  if ch > 80 then
    ui.panel(x, cy, w, ch, T.bg, 10)
    local scoped = not console.project or console.project == p.dir
    local lines = scoped and console.lines or { "Use Log or Build .exe to see output for this project." }
    ui.label(scoped and console.title or "Output", x + 14, cy + 6, w - 28, 24, 13, T.accent)
    forge.gfx.clip(x, cy + 32, w, ch - 38)
    local lineH = 18
    local maxLines = math.floor((ch - 42) / lineH)
    local lastStart = math.max(1,#lines-maxLines+1)
    if scoped and ui.active() and ui.inside(x,cy,w,ch) and ui.wheelY~=0 then
      console.scroll=math.max(0,math.min(lastStart-1,(console.scroll or 0)+math.floor(ui.wheelY*3)))
    end
    local first = math.max(1,lastStart-(scoped and (console.scroll or 0) or 0))
    forge.gfx.font("C:\\Windows\\Fonts\\consola.ttf")
    for i=first,math.min(#lines,first+maxLines-1) do
      local yy=cy+34+(i-first)*lineH
      local file,line
      if scoped and console.project then file,line=diagnostic(p,lines[i]) end
      forge.gfx.color(file and T.accent or T.text)
      forge.gfx.text(lines[i],x+14,yy,13)
      if file and ui.hit(x,yy,w,lineH) then openDiagnostic(p,file,line); break end
    end
    forge.gfx.font(nil)
    forge.gfx.clip()
  end
end

local function drawDialog(w, h)
  ui.layer = 1
  forge.gfx.color(0, 0, 0, 0.6)
  forge.gfx.rect("fill", 0, 0, w, h)
  local dw, dh = 900, 400
  local x, y = (w - dw) / 2, (h - dh) / 2
  ui.panel(x, y, dw, dh, T.panel, 14)
  ui.label("New project", x + 24, y + 18, dw, 30, 22, T.text)
  ui.label("Name", x + 24, y + 62, 200, 20, 13, T.dim)
  ui.textbox(dialog.name, x + 24, y + 84, dw - 48, 42, "My Project")
  ui.label("Template", x + 24, y + 140, 200, 20, 13, T.dim)
  local cw = (dw - 48 - 10 * (#TEMPLATES - 1)) / #TEMPLATES
  for i, t in ipairs(TEMPLATES) do
    local cx = x + 24 + (i - 1) * (cw + 10)
    local cy = y + 164
    local sel = dialog.template == t.id
    forge.gfx.color(sel and T.panel2 or T.bg)
    forge.gfx.rect("fill", cx, cy, cw, 130, 10)
    forge.gfx.color(sel and T.accent or T.line)
    forge.gfx.rect("line", cx + 0.5, cy + 0.5, cw - 1, 129, 10)
    ui.label(t.name, cx + 14, cy + 10, cw - 28, 26, 17, sel and T.accent or T.text)
    forge.gfx.color(T.dim)
    forge.gfx.text(t.desc, cx + 14, cy + 42, 13, math.floor(cw - 28))
    if ui.hit(cx, cy, cw, 130) then dialog.template = t.id end
  end
  local valid = dialog.name.text:match("%S") ~= nil
  ui.label("Saved in " .. P.projects, x + 24, y + dh - 56, dw - 300, 30, 12, T.dim)
  if ui.button("Cancel", x + dw - 252, y + dh - 58, 104, 40, "ghost") then dialog = nil end
  if ui.button("Create", x + dw - 136, y + dh - 58, 112, 40, "primary", not valid) and dialog then
    actions.create((dialog.name.text:gsub("^%s+", ""):gsub("%s+$", "")), dialog.template)
    dialog = nil
  end
  if ui.clicked and dialog and not ui.inside(x, y, dw, dh) then dialog = nil end
  ui.layer = 0
end

function forge.draw()
  local w, h = forge.gfx.size()
  ui.beginFrame()
  ui.activeLayer = (dialog or ask.open or packageProject.open) and 1 or 0
  forge.gfx.clear(T.bg)

  drawTopBar(w)
  local listW = 330
  selected=sidebar:draw(0,60,listW,h-60-28,projects,others,selected,drawIcon) or selected
  drawDetails(listW + 28, 84, w - listW - 56, h - 84 - 44)

  -- status bar
  ui.panel(0, h - 28, w, 28, T.panel, 0)
  ui.label(status ~= "" and status or (#projects .. " Forge projects, " .. #others .. " other"), 16, h - 28, w - 32, 28, 12, T.dim)

  if dialog then drawDialog(w, h) end
  if ask.open then ask.draw(w,h,selected,editSource) end
  if packageProject.open then packageProject.draw(w,h) end
  ui.endFrame()
end
