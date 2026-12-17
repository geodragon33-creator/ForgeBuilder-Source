-- Forge Builder MCP server ("forge mcp")
-- Speaks the Model Context Protocol over stdin/stdout (one JSON-RPC message per line),
-- so AI apps (Claude Desktop, Claude Code, VS Code, local AI tools...) can work on Forge projects.
local json = require("forge.json")
local P = forge.sys.paths()

local PROTOCOL = "2025-06-18"

-- ---------------------------------------------------------------- helpers
local function log(...) forge.log("[mcp] " .. table.concat({ ... }, " ")) end   -- goes to stderr
local function join(a, b) return (a:gsub("[\\/]+$", "")) .. "\\" .. b end
local function baseName(p) return p:match("([^\\/]+)[\\/]*$") or p end

local function send(msg)
  io.stdout:write(json.encode(msg), "\n")
  io.stdout:flush()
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
  if cfg.renderer == "3d" then return "3d" end
  local w = cfg.window or {}
  if w.borderless or w.transparent then return "widget" end
  return "app"
end

-- all Forge projects: ForgeBuilder\projects\* and any sibling folder with a project.lua
local function projects()
  local list, seen = {}, {}
  local function add(dir)
    local key = dir:lower()
    if seen[key] then return end
    local cfg = readProjectLua(dir)
    if not cfg then return end
    seen[key] = true
    list[#list + 1] = { name = cfg.name or baseName(dir), folder = dir, type = kindOf(cfg), cfg = cfg }
  end
  for _, e in ipairs(forge.fs.list(P.projects)) do if e.dir then add(join(P.projects, e.name)) end end
  for _, e in ipairs(forge.fs.list(P.workspace)) do
    if e.dir and e.name ~= "ForgeBuilder" then
      local dir = join(P.workspace, e.name)
      if forge.fs.exists(join(dir, "project.lua")) then add(dir)
      elseif not forge.fs.exists(join(dir, "project.godot")) then
        for _, sub in ipairs(forge.fs.list(dir)) do     -- one level deeper: folders of Forge projects
          if sub.dir and forge.fs.exists(join(join(dir, sub.name), "project.lua")) then add(join(dir, sub.name)) end
        end
      end
    end
  end
  table.sort(list, function(a, b) return a.name:lower() < b.name:lower() end)
  return list
end

local function findProject(name)
  if type(name) ~= "string" or name == "" then return nil, "Give the project name (see list_projects)." end
  local want = name:lower()
  for _, p in ipairs(projects()) do
    if p.name:lower() == want or baseName(p.folder):lower() == want or p.folder:lower() == want then return p end
  end
  return nil, "No Forge project called '" .. name .. "'. Use list_projects to see them."
end

-- a file path inside a project; refuses anything that would leave the project folder
local function projectPath(p, rel)
  if type(rel) ~= "string" or rel == "" then return nil, "Give a file path relative to the project, like main.lua" end
  rel = rel:gsub("/", "\\")
  if rel:match("^%a:") or rel:match("^\\") then return nil, "Use a path relative to the project folder." end
  for part in rel:gmatch("[^\\]+") do
    if part == ".." then return nil, "Paths may not contain '..'." end
  end
  return join(p.folder, rel)
end

local function text(s) return { type = "text", text = s } end
local function result(content, isError)
  return { content = content, isError = isError or false }
end
local function ok(s) return result({ text(s) }) end
local function fail(s) return result({ text(s) }, true) end

local function tail(s, maxLines)
  local lines = {}
  for line in (s or ""):gsub("\r", ""):gmatch("([^\n]*)\n?") do lines[#lines + 1] = line end
  while #lines > 0 and lines[#lines] == "" do lines[#lines] = nil end
  if #lines > maxLines then
    local cut = { "... (" .. (#lines - maxLines) .. " earlier lines)" }
    for i = #lines - maxLines + 1, #lines do cut[#cut + 1] = lines[i] end
    lines = cut
  end
  return table.concat(lines, "\n")
end

-- run forge-app with arguments and wait; returns exit code, captured output
local function runForge(args, timeout)
  local out = join(P.root, "build\\mcp-output.txt")
  local cmd = { P.forge }
  for _, a in ipairs(args) do cmd[#cmd + 1] = a end
  local id, err = forge.sys.spawn(cmd, { output = out, cwd = P.root })
  if not id then return -1, "Could not start Forge Builder: " .. tostring(err) end
  local code, why = forge.sys.wait(id, timeout or 120)
  if not code then
    forge.sys.kill(id)
    return -1, "Timed out after " .. (timeout or 120) .. " seconds."
  end
  return code, forge.fs.read(out) or ""
end

local function listFiles(dir, prefix, out, depth)
  if depth > 6 or #out > 800 then return end
  for _, e in ipairs(forge.fs.list(dir)) do
    local first = e.name:sub(1, 1)
    if first ~= "." and e.name ~= "dist" then
      local rel = prefix == "" and e.name or (prefix .. "/" .. e.name)
      if e.dir then
        out[#out + 1] = rel .. "/"
        listFiles(join(dir, e.name), rel, out, depth + 1)
      else
        local info = forge.fs.info(join(dir, e.name))
        out[#out + 1] = rel .. "  (" .. (info and info.size or 0) .. " bytes)"
      end
    end
  end
end

-- ---------------------------------------------------------------- tools
local tools = {}
local order = {}
local function tool(name, description, properties, required, fn)
  tools[name] = {
    def = { name = name, description = description,
            inputSchema = { type = "object", properties = json.object(properties or {}), required = required or json.array({}) } },
    fn = fn,
  }
  order[#order + 1] = name
end
local function str(desc) return { type = "string", description = desc } end

tool("forge_guide",
  "Read this FIRST. The complete Forge Builder guide for AI assistants: project layout, the Lua API " ..
  "(forge.gfx, forge.window, forge.input, forge.d3 3D, forge.audio, forge.ui UI kit, forge.scene), and the workflow.",
  {}, nil, function()
    local g = forge.fs.read(join(P.root, "docs\\AI_GUIDE.md"))
    if not g then return fail("AI_GUIDE.md not found in " .. P.root) end
    return ok(g)
  end)

tool("list_projects", "List all Forge Builder projects with their type (app, widget, 3d) and folder.",
  {}, nil, function()
    local lines = {}
    for _, p in ipairs(projects()) do lines[#lines + 1] = string.format("%s  [%s]  %s", p.name, p.type, p.folder) end
    if #lines == 0 then return ok("No Forge projects yet. Use create_project.") end
    return ok(table.concat(lines, "\n"))
  end)

tool("list_templates", "List the templates create_project can start from.",
  {}, nil, function()
    local lines = {}
    for _, e in ipairs(forge.fs.list(P.templates)) do if e.dir then lines[#lines + 1] = e.name end end
    table.sort(lines)
    return ok("Templates: " .. table.concat(lines, ", ") ..
      "\napp = normal window, widget = see-through desktop widget, scene3d = 3D scene (editable in Forge Editor), " ..
      "uidemo = UI kit showcase, audiodemo = sound and music")
  end)

tool("create_project", "Create a new Forge project in ForgeBuilder\\projects from a template.",
  { name = str("Project name, e.g. 'Weather Widget'"), template = str("Template: app, widget, scene3d, uidemo or audiodemo (default app)") },
  json.array({ "name" }), function(a)
    if type(a.name) ~= "string" or not a.name:match("^[%w %-_]+$") then
      return fail("Use letters, numbers, spaces, '-' or '_' in the name.")
    end
    local code, out = runForge({ "new", a.name, "--template", a.template or "app" }, 60)
    return result({ text(tail(out, 40)) }, code ~= 0)
  end)

tool("list_files", "List the files in a project (hidden folders and dist are skipped).",
  { project = str("Project name") }, json.array({ "project" }), function(a)
    local p, err = findProject(a.project)
    if not p then return fail(err) end
    local out = {}
    listFiles(p.folder, "", out, 0)
    return ok(p.name .. " (" .. p.folder .. ")\n" .. table.concat(out, "\n"))
  end)

tool("read_file", "Read a text file from a project (e.g. main.lua, project.lua, scenes/main.scene.lua).",
  { project = str("Project name"), path = str("File path relative to the project folder") },
  json.array({ "project", "path" }), function(a)
    local p, err = findProject(a.project)
    if not p then return fail(err) end
    local full, perr = projectPath(p, a.path)
    if not full then return fail(perr) end
    local data = forge.fs.read(full)
    if not data then return fail("File not found: " .. a.path) end
    if data:find("\0", 1, true) then return fail(a.path .. " is a binary file (" .. #data .. " bytes).") end
    return ok(data)
  end)

tool("write_file", "Create or replace a text file in a project with the full new contents. " ..
  "If the project is running, saving a .lua file reloads it automatically.",
  { project = str("Project name"), path = str("File path relative to the project folder"), content = str("The complete file contents") },
  json.array({ "project", "path", "content" }), function(a)
    local p, err = findProject(a.project)
    if not p then return fail(err) end
    local full, perr = projectPath(p, a.path)
    if not full then return fail(perr) end
    if type(a.content) ~= "string" then return fail("content must be text") end
    local dir = full:match("^(.*)\\")
    if dir then forge.fs.mkdir(dir) end
    if not forge.fs.write(full, a.content) then return fail("Could not write " .. a.path) end
    return ok("Saved " .. a.path .. " (" .. #a.content .. " bytes)")
  end)

tool("test_project", "Run a project for a moment without user input, then return its log (errors, print output) " ..
  "and a screenshot. Use after every change to check the result.",
  { project = str("Project name"), frames = { type = "integer", description = "Frames to run before the screenshot (default 60)" } },
  json.array({ "project" }), function(a)
    local p, err = findProject(a.project)
    if not p then return fail(err) end
    local shot = join(p.folder, ".forge\\mcp-shot.png")
    local frames = tostring(math.max(1, math.min(tonumber(a.frames) or 60, 3000)))
    local code, out = runForge({ "shot", p.folder, shot, "--frames", frames }, 90)
    local logText = forge.fs.read(join(p.folder, ".forge\\log.txt")) or out
    local status = code == 0 and "Ran cleanly." or (code == 2 and "SCRIPT ERROR - see the log." or ("Exit code " .. code .. "."))
    local content = { text(status .. "\n\nLog:\n" .. tail(logText, 60)) }
    local b64 = forge.fs.readBase64(shot)
    if b64 then content[#content + 1] = { type = "image", data = b64, mimeType = "image/png" } end
    return result(content, code ~= 0)
  end)

tool("run_project", "Open a project in its own window on the user's screen (it keeps running; scripts reload when saved).",
  { project = str("Project name") }, json.array({ "project" }), function(a)
    local p, err = findProject(a.project)
    if not p then return fail(err) end
    local id = forge.sys.spawn({ P.forge, "run", p.folder })
    if not id then return fail("Could not start the project.") end
    return ok("Started " .. p.name .. ". Its log is at " .. join(p.folder, ".forge\\log.txt") .. " (use get_log).")
  end)

tool("get_log", "Read the log of the last run of a project (print output and script errors with line numbers).",
  { project = str("Project name") }, json.array({ "project" }), function(a)
    local p, err = findProject(a.project)
    if not p then return fail(err) end
    local l = forge.fs.read(join(p.folder, ".forge\\log.txt"))
    if not l then return ok("No log yet - run or test the project first.") end
    return ok(tail(l, 150))
  end)

tool("build_exe", "Build a standalone .exe of a project (with its icon, no splash screen) in ForgeBuilder\\dist.",
  { project = str("Project name") }, json.array({ "project" }), function(a)
    local p, err = findProject(a.project)
    if not p then return fail(err) end
    local code, out = runForge({ "build", p.folder }, 180)
    return result({ text(tail(out, 40)) }, code ~= 0)
  end)

tool("open_editor", "Open a 3D project's scene in Forge Editor for the user.",
  { project = str("Project name") }, json.array({ "project" }), function(a)
    local p, err = findProject(a.project)
    if not p then return fail(err) end
    if p.type ~= "3d" then return fail(p.name .. " is not a 3D project.") end
    local id = forge.sys.spawn({ P.forge, "run", join(P.root, "editor"), "--", p.folder })
    if not id then return fail("Could not open Forge Editor.") end
    return ok("Forge Editor opened for " .. p.name .. " (scene: scenes/main.scene.lua).")
  end)

-- ---------------------------------------------------------------- JSON-RPC
local function handle(msg)
  local method, id = msg.method, msg.id
  if method == "initialize" then
    local want = msg.params and msg.params.protocolVersion
    return { protocolVersion = type(want) == "string" and want or PROTOCOL,
             capabilities = { tools = json.object({ listChanged = false }) },
             serverInfo = { name = "forge-builder", version = forge.version },
             instructions = "Forge Builder is the user's own engine for apps, widgets and games (Lua scripts, C++ core). " ..
               "Call forge_guide first to learn the API. Typical loop: read_file -> write_file -> test_project." }
  elseif method == "ping" then
    return json.object({})
  elseif method == "tools/list" then
    local list = {}
    for _, name in ipairs(order) do list[#list + 1] = tools[name].def end
    return { tools = list }
  elseif method == "tools/call" then
    local params = msg.params or {}
    local t = tools[params.name]
    if not t then return nil, { code = -32602, message = "Unknown tool: " .. tostring(params.name) } end
    local okCall, res = pcall(t.fn, params.arguments or {})
    if not okCall then return fail("Tool error: " .. tostring(res)) end
    return res
  elseif id == nil then
    return nil   -- notifications (e.g. notifications/initialized) need no answer
  end
  return nil, { code = -32601, message = "Method not found: " .. tostring(method) }
end

log("Forge Builder MCP server " .. forge.version .. " ready (" .. P.root .. ")")
for line in io.stdin:lines() do
  line = line:gsub("\r$", "")
  if line ~= "" then
    local msg, err = json.decode(line)
    if not msg then
      send({ jsonrpc = "2.0", id = json.null, error = { code = -32700, message = tostring(err) } })
    elseif msg.id ~= nil or msg.method then
      local res, rpcErr = handle(msg)
      if msg.id ~= nil and msg.id ~= json.null then
        if rpcErr then send({ jsonrpc = "2.0", id = msg.id, error = rpcErr })
        else send({ jsonrpc = "2.0", id = msg.id, result = res or json.object({}) }) end
      end
    end
  end
end
log("stdin closed - exiting")
