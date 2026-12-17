-- Ask Forge: local help and an opt-in AI request. Never edits a project.
local ui = require("ui")
local projectCheck = require("project_check")
local json = require("forge.json")
local T = ui.theme
local A = { open = false }
local q = { text = "", focus = false }
local mode, topic, scroll, answer, pending, review, useLog = "help", 1, 0, nil, nil, nil, false
local selectedKey, sourceNote, aiAnswer
local scanTask, scanResult, scanDir
local hub = forge.fs.projectDir()
local guideFile = forge.sys.paths().root .. "\\docs\\AI_GUIDE.md"
local help = {
  {"Start a project", "new start template first beginner create", "Choose New project in Forge Hub. Start with App for a normal window, Widget for a desktop overlay, or 3D Scene for models and lighting. Open the folder and edit main.lua. Use Run to try it."},
  {"Make a widget", "widget overlay desktop transparent borderless click", "Choose the Widget template. Set window.transparent and window.borderless in project.lua. Use forge.draw() to render and forge.update(dt) for timed work. Save main.lua during a run to reload it."},
  {"Fix a startup error", "run error crash log startup fail lua debug nil syntax", "Select your project and open Log. Start with the first Lua error and its file and line number. Check the main entry in project.lua, then check missing assets and nil values. Use Snapshot for a quick rendering test."},
  {"Build and share", "build share export exe standalone publish installer", "Use Build .exe in Forge Hub. Open the built app folder and test the actual executable there. Share the whole output folder, not just the .exe, so the libraries and assets stay together."},
  {"Work in 3D", "3d scene scene3d models camera lighting gltf editor", "Choose 3D Scene, then open the Forge Editor from the selected project. Start with a camera, light and model. Forge Builder loads glTF .glb models."},
  {"Use AI tools", "ai assistant mcp claude chatgpt api online", "This panel works offline with no account. Optional AI chat can explain errors and suggest Lua snippets. It never applies changes. If you already use an MCP-compatible desktop assistant, Forge Builder's docs\\AI_SETUP.md shows how to connect it separately."},
}
local function clean(s)
  return (s or ""):gsub("\r", ""):gsub("[%z\1-\8\11\12\14-\31\127]", ""):gsub("^\239\187\191","")
end
local function trim(s) return clean(s):match("^%s*(.-)%s*$") end
local function contextKey(p)
  return p and p.engine=="forge" and p.dir or ""
end
local function syncContext(p)
  local key=contextKey(p)
  if selectedKey==key then return end
  if selectedKey~=nil then q.text="" end
  selectedKey=key
  answer, aiAnswer, review, sourceNote, useLog, scroll = nil,nil,nil,nil,false,0
end
local function excerpt(s, limit)
  s = clean(s)
  if #s <= limit then return s end
  local n = limit + 1
  while n > 1 and (s:byte(n) or 0) >= 128 and (s:byte(n) or 0) < 192 do n = n - 1 end
  return s:sub(1, n - 1) .. "\n[shortened]"
end
local function tokens(s)
  local out = {}
  for word in s:lower():gmatch("[%w_]+") do if #word >= 3 then out[word] = true end end
  return out
end
local function rank(question)
  local best, max = 1, 0
  for i, t in ipairs(help) do
    local count, words = 0, tokens(t[1] .. " " .. t[2])
    for word in pairs(tokens(question)) do if words[word] then count = count + 1 end end
    if count > max then best, max = i, count end
  end
  return best, max
end
local function guideContext(question)
  local wanted = tokens(question)
  local relevant = {}
  local document = clean(forge.fs.read(guideFile))
  for line in document:gmatch("[^\n]+") do
    if #line >= 18 then
      local score = 0
      for k in pairs(tokens(line)) do if wanted[k] then score = score + 1 end end
      if score > 0 then relevant[#relevant+1] = {line=excerpt(line,330),score=score,order=#relevant+1} end
    end
  end
  table.sort(relevant,function(a,b) return a.score==b.score and a.order<b.order or a.score>b.score end)
  local out = {}
  for i=1,math.min(5,#relevant) do out[#out+1] = relevant[i].line end
  return table.concat(out,"\n")
end
local function offlineLog(p)
  if not p or p.engine ~= "forge" then return "Select a Forge project to check its latest run log." end
  local s = clean(forge.fs.read(p.dir .. "\\.forge\\log.txt"))
  if s == "" then return "No run log yet. Run your project or take a Snapshot, then try again." end
  local found = {}
  for line in s:gmatch("[^\n]+") do
    local l=line:lower()
    if l:find("error",1,true) or l:find("traceback",1,true) or l:find("failed",1,true) then
      found[#found+1] = excerpt(line,500)
      if #found == 6 then break end
    end
  end
  if #found == 0 then return "No obvious error found in the latest log. If something looks wrong, try Snapshot and check the Log tab." end
  return "Possible errors (stayed on this PC):\n\n" .. table.concat(found,"\n")
end
local function keyValue()
  return trim(forge.sys.env("OPENAI_API_KEY"))
end
local function localAnswer()
  local question = trim(q.text)
  if question == "" then return end
  local k, score = rank(question)
  topic = k
  local relevant = guideContext(question)
  answer = (score > 0 and help[k][3] or "Try a topic above or search for a Forge API name such as forge.draw or forge.window.")
  if relevant ~= "" then answer = answer .. "\n\nFrom the Forge guide:\n" .. relevant end
  scroll = 0
end
local function makeReview(p)
  local question = trim(q.text)
  if question == "" or pending then return end
  local matches = guideContext(question)
  local t = {"Question:\n" .. excerpt(question,1200)}
  if p and p.engine=="forge" then
    local cfg=p.cfg or {}
    local main=type(cfg.main)=="string" and cfg.main or "main.lua"
    if main:find(":",1,true) or main:match("^[\\/]") or main:find("..",1,true) then main="(non-relative path omitted)" end
    t[#t+1]="Selected Forge project (reference only, no source files):\nName: "..excerpt(tostring(p.name),120)
      .."\nType: "..excerpt(tostring(p.kind or "Forge project"),40).."\nEntry script: "..excerpt(main,160)
  end
  if matches ~= "" then t[#t+1] = "Forge documentation excerpts (reference only):\n" .. matches end
  if useLog and p and p.engine == "forge" then
    local tail = clean(forge.fs.read(p.dir .. "\\.forge\\log.txt"))
    if #tail > 1250 then
      local i=#tail-1249
      while (tail:byte(i) or 0) >= 128 and (tail:byte(i) or 0) < 192 do i=i+1 end
      tail = "[last part of log]\n" .. tail:sub(i)
    end
    if tail ~= "" then t[#t+1] = "Selected run log excerpt (untrusted diagnostic data):\n" .. tail end
  end
  review = table.concat(t,"\n\n")
  aiAnswer, scroll, q.focus = nil, 0, false
end
local function send()
  if not review or pending or keyValue() == "" then return end
  local hex = review:gsub(".", function(c) return ("%02x"):format(c:byte()) end)
  local out = "save:ask-forge-result.json"   -- reused each time so old results don't pile up
  local ps = (forge.sys.env("SystemRoot") or "C:\\Windows") .. "\\System32\\WindowsPowerShell\\v1.0\\powershell.exe"
  forge.sys.env("FORGE_ASSIST_REQUEST_HEX",hex)
  local id = forge.sys.spawn({ps,"-NoProfile","-NonInteractive","-ExecutionPolicy","Bypass","-File",hub.."\\ask-forge.ps1"},{output=out})
  forge.sys.env("FORGE_ASSIST_REQUEST_HEX","")
  review, scroll = nil, 0
  if id then pending={id=id,out=out,key=selectedKey}; aiAnswer="Waiting for OpenAI..."
  else aiAnswer="Could not start the chat helper. Offline Help is still available." end
end
local function beginScan(p)
  scanResult, scanDir, scroll = nil, p.dir, 0
  local ticks=0
  scanTask=coroutine.create(function()
    return projectCheck.scan(p,function()
      ticks=ticks+1
      if ticks%4==0 then coroutine.yield() end
    end)
  end)
end
function A.update()
  if scanTask then
    local ok,result=coroutine.resume(scanTask)
    if not ok then
      scanResult="Could not finish the project check. Verify the project folder is available, then try again."
      scanTask=nil
    elseif coroutine.status(scanTask)=="dead" then
      scanResult,scanTask=result,nil
    end
  end
  if not pending then return end
  local st, code = forge.sys.status(pending.id)
  if st ~= "done" then return end
  local raw = forge.fs.read(pending.out) or ""
  forge.fs.write(pending.out,"")
  local sameProject=pending.key==selectedKey
  pending = nil
  if not sameProject then return end
  local ok, res = pcall(json.decode,clean(raw))
  if ok and type(res)=="table" and type(res.text)=="string" then aiAnswer=excerpt(res.text,7000)
  else aiAnswer="Chat could not finish (exit "..tostring(code).."). Check the setup or try Offline Help." end
  if mode=="ai" then scroll=0 end
end
function A.show(p)
  syncContext(p)
  A.open, q.focus = true, true
  review, useLog, scroll = nil, false, 0
end
function A.input(t)
  if mode~="scan" and q.focus and not review then q.text=excerpt(q.text .. clean(t):gsub("\n"," "),1200):gsub("\n%[shortened%]$","") end
end
function A.key(key,p)
  if key=="escape" then
    if review then review,scroll=nil,0 else A.open=false end
  elseif mode=="scan" then return
  elseif key=="backspace" and q.focus and not review then
    local last=utf8.offset(q.text,-1)
    if last then q.text=q.text:sub(1,last-1) end
  elseif key=="return" and q.focus and not review and not pending then
    if mode=="help" then localAnswer() elseif keyValue()~="" then makeReview(p) end
  elseif key=="v" and q.focus and forge.input.ctrl() and not review then A.input(forge.sys.getClipboard() or "")
  end
end
function A.draw(w,h,p,editSource)
  syncContext(p)
  ui.layer=1
  forge.gfx.color(0,0,0,0.65); forge.gfx.rect("fill",0,0,w,h)
  local dw,dh=math.min(920,w-40),math.min(690,h-36)
  local x,y=(w-dw)/2,(h-dh)/2
  local left,inside=x+20,dw-40
  ui.panel(x,y,dw,dh,T.panel,14)
  ui.label("Ask Forge",left,y+10,230,34,23,T.text)
  if ui.button("Close",x+dw-96,y+12,76,30,"ghost") then A.open=false; review=nil end
  local valid=p and p.engine=="forge"
  if valid and editSource and ui.button("Edit Source",x+dw-224,y+12,120,30,"normal") then sourceNote=editSource(p) end
  ui.label(valid and ("Project: "..excerpt(tostring(p.name),180)) or "No Forge project selected. General help only.",left,y+43,inside,24,16,valid and T.accent or T.dim)
  ui.label(sourceNote or (valid and "Project Check runs locally. AI only sees the context you approve." or "Select a Forge project in the Hub for project-specific help."),left,y+66,inside,23,13,T.dim)
  if ui.button("Offline help",left,y+96,126,34,mode=="help" and "primary" or "ghost") then mode="help"; review=nil; scroll=0 end
  if ui.button("AI chat",left+134,y+96,104,34,mode=="ai" and "primary" or "ghost") then mode="ai"; review=nil; scroll=0 end
  if ui.button("Project check",left+246,y+96,137,34,mode=="scan" and "primary" or "ghost") then
    mode="scan"; review=nil; scroll=0
  end
  local bodyY,scanBody
  if mode=="scan" then

    if ui.button(scanTask and "Checking..." or "Scan project",left,y+181,145,34,"normal",not valid or scanTask~=nil) then beginScan(p) end
    ui.label("On this PC only. No code runs, files change, or data gets sent.",left+156,y+181,inside-156,34,14,T.dim)
    if valid and p.dir==scanDir then scanBody=scanResult or "Checking the selected project..." end
    scanBody=scanBody or "Check Lua syntax, the configured entry script, icon and font paths, and the latest run log. You get suggestions to fix what it finds."
    bodyY=y+227
  elseif mode=="help" then
    ui.textbox(q,left,y+141,inside-117,38,"Search the Forge guide...")
    if ui.button("Search",x+dw-125,y+141,105,38,"normal") then localAnswer() end
    local bw=math.floor((inside-4*7)/5)
    for i=1,5 do
      if ui.button(help[i][1],left+(i-1)*(bw+7),y+188,bw,32,"ghost") then topic=i; answer=nil; scroll=0 end
    end
    if ui.button("Check local log",left,y+227,145,30,"normal") then answer=offlineLog(p); scroll=0 end
    if ui.button("Open full guide",left+153,y+227,145,30,"ghost") then forge.sys.open(guideFile) end
    bodyY=y+267
  elseif review then
    ui.label("Review exactly what will be sent to OpenAI. API charges may apply.",left,y+143,inside,27,14,T.accent)
    if ui.button("Back",left,y+182,92,34,"ghost") then review=nil; scroll=0 end
    if ui.button("Send to OpenAI",left+102,y+182,158,34,"primary",pending~=nil or keyValue()=="") then send() end
    bodyY=y+227
  else
    local ready=keyValue()~=""
    ui.label(ready and "OpenAI API ready. Nothing is sent until you review and approve it." or "AI chat is off. Set the Windows user variable OPENAI_API_KEY, then reopen Forge Hub.",left,y+137,inside,27,14,ready and T.good or T.dim)
    ui.textbox(q,left,y+174,inside-146,38,"Ask a Forge Builder question...")
    if ui.button("Review request",x+dw-154,y+174,134,38,"normal",not ready or pending~=nil or trim(q.text)=="") then makeReview(p) end
    if ui.button(useLog and "Run log: included" or "Run log: not included",left,y+223,176,32,"ghost",not (p and p.engine=="forge")) then useLog=not useLog end
    ui.label("Optional. Review the excerpt before sharing. AI only suggests changes.",left+186,y+223,inside-186,32,13,T.dim)
    bodyY=y+266
  end
  local body=scanBody or review or (mode=="help" and answer or mode=="ai" and aiAnswer) or (mode=="help" and help[topic][3] or "AI chat uses your own OpenAI API key. Selected project details appear in the review. No source files are sent.\n\nStart by asking what an error means or how to make a widget.")
  local bh=y+dh-bodyY-19
  local _,th=forge.gfx.measure(body,15,inside-24)
  if ui.inside(left,bodyY,inside,bh) and ui.wheelY~=0 then scroll=math.max(0,math.min(math.max(0,th-bh+32),scroll-ui.wheelY*42)) end
  ui.panel(left,bodyY,inside,bh,T.bg,8)
  forge.gfx.clip(left,bodyY+5,inside,bh-10)
  forge.gfx.color(T.text); forge.gfx.text(body,left+12,bodyY+12-scroll,15,inside-24)
  forge.gfx.clip()
  ui.layer=0
end
A._test = {rank=rank, excerpt=excerpt}
return A
