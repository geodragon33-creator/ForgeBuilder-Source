local ui=require("ui")
local json=require("forge.json")
local gfx=forge.gfx
local T=ui.theme
local M={open=false,scroll=0,serial=0}
local hub=forge.fs.projectDir()
local sysroot=forge.sys.env("SystemRoot") or "C:\\Windows"
local powershell=sysroot.."\\System32\\WindowsPowerShell\\v1.0\\powershell.exe"
local function join(a,b) return a:gsub("[\\/]+$","").."\\"..b end
local function normalize(path)
  return path:gsub("/","\\"):gsub("^%.\\",""):lower()
end
local function spawn(mode,choice)
  M.serial=M.serial+1
  M.result=join(hub,".forge\\export-result.json")   -- reused so old files don't pile up
  forge.fs.write(M.result,"")
  local cmd={powershell,"-NoProfile","-NonInteractive","-ExecutionPolicy","Bypass","-File",
    join(hub,"project-export.ps1"),"-Mode",mode,"-Project",M.project.dir,"-Result",M.result}
  if choice then
    cmd[#cmd+1]="-Choice"; cmd[#cmd+1]=choice
    cmd[#cmd+1]="-Name"; cmd[#cmd+1]=M.project.name
  end
  local pid,err=forge.sys.spawn(cmd)
  if pid then
    M.job=pid
    M.mode=mode
    M.message=mode=="Preview" and "Reading project files..." or "Building and zipping the reviewed files..."
  else M.message="Could not start export: "..tostring(err) end
end
local function preview()
  M.files,M.zip,M.scroll,M.error=nil,nil,0,nil
  spawn("Preview")
end
function M.show(p)
  if M.job then return end
  M.open,M.project=true,p
  preview()
end
function M.key(key)
  if key=="escape" and not M.job then M.open=false end
end
function M.update()
  if not M.job then return end
  if forge.sys.status(M.job)~="done" then return end
  M.job=nil
  local raw=forge.fs.read(M.result)
  local data
  if raw and raw:find("%S") then
    local ok,decoded=pcall(json.decode,raw)
    if ok and type(decoded)=="table" then data=decoded end
  end
  if not data or not data.ok then
    M.message="Export did not finish."
    M.error=data and data.error or "No result from the export helper. Try reopening the Hub."
  elseif M.mode=="Preview" then
    M.files=data.files or {}
    local main=normalize(tostring((M.project.cfg or {}).main or "main.lua"))
    for _,f in ipairs(M.files) do
      local rel=normalize(f.path)
      f.required=rel=="project.lua" or rel==main
      if f.required then f.include=true end
    end
    M.message="Uncheck anything you don't want to share."
  else
    M.zip=data.zip
    M.message="ZIP created. Open Export Folder to find it."
  end
end
local function create()
  local files={}
  for _,f in ipairs(M.files or {}) do
    if f.include then files[#files+1]={path=f.path,size=f.size,stamp=f.stamp} end
  end
  local choice=join(hub,".forge\\export-choice.json")
  if not forge.fs.write(choice,json.encode({files=files})) then M.error="Could not save export selection."; return end
  M.error,M.zip=nil,nil
  spawn("Zip",choice)
end
local function clipped(text,x,y,w,h,size,color)
  gfx.clip(x,y,w,h)
  ui.label(text,x,y,w,h,size,color)
  gfx.clip()
end
function M.draw(w,h)
  ui.layer=1
  gfx.color(0,0,0,0.64); gfx.rect("fill",0,0,w,h)
  local dw,dh=math.min(870,w-48),math.min(625,h-48)
  local x,y=(w-dw)/2,(h-dh)/2
  ui.panel(x,y,dw,dh,T.panel,14)
  clipped("Export ZIP  /  "..M.project.name,x+22,y+12,dw-44,34,22,T.text)
  clipped(M.message or "",x+22,y+49,dw-44,24,14,T.dim)
  clipped("Forge adds the EXE, runtime, libraries, and bundled notices automatically.",x+22,y+75,dw-44,22,13,T.dim)
  local left,top,width=x+22,y+105,dw-44
  local height=dh-230
  ui.panel(left,top,width,height,T.bg,8)
  local visible=math.floor((height-8)/26)
  local files=M.files or {}
  local max=math.max(0,#files-visible)
  if ui.inside(left,top,width,height) and ui.wheelY~=0 then M.scroll=math.max(0,math.min(max,M.scroll-math.floor(ui.wheelY*3))) end
  if ui.button("Up",x+22,y+dh-117,52,28,"ghost",M.scroll==0) then M.scroll=math.max(0,M.scroll-visible) end
  if ui.button("Down",x+78,y+dh-117,60,28,"ghost",M.scroll==max) then M.scroll=math.min(max,M.scroll+visible) end
  ui.label(#files>0 and ("%d-%d of %d project files"):format(M.scroll+1,math.min(M.scroll+visible,#files),#files) or "No file list",x+150,y+dh-117,dw-180,28,13,T.dim)
  for i=M.scroll+1,math.min(M.scroll+visible,#files) do
    local f=files[i]
    local yy=top+4+(i-M.scroll-1)*26
    if ui.inside(left+2,yy,width-4,26) then ui.panel(left+2,yy,width-4,26,T.panel2,4) end
    ui.label(f.required and "[fixed]" or (f.include and "[x]" or "[ ]"),left+10,yy,64,26,13,f.include and T.accent or T.dim)
    clipped(f.path,left+72,yy,width-159,26,13,f.include and T.text or T.dim)
    ui.label(("%d KiB"):format(math.ceil(f.size/1024)),left+width-73,yy,70,26,12,T.dim,"center")
    if not f.required and not M.job and ui.hit(left+2,yy,width-4,26) then f.include=not f.include end
  end
  local included=0
  for _,f in ipairs(files) do if f.include then included=included+1 end end
  local status=M.zip and M.zip:match("([^\\]+)$") or (included.." selected  |  Hidden files, caches and common credentials are skipped.")
  if M.error then
    local err=M.error:match("(ERROR: [^\r\n]+)") or M.error:gsub("[\r\n]+"," ")
    clipped(err,x+22,y+dh-87,dw-44,29,13,T.danger)
  else clipped(status,x+22,y+dh-87,dw-44,29,13,T.dim) end
  local by=y+dh-48
  if ui.button("Close",x+22,by,86,34,"ghost",M.job~=nil) then M.open=false end
  if ui.button("Refresh",x+116,by,92,34,"ghost",M.job~=nil) then preview() end
  if M.zip and ui.button("Open Export Folder",x+218,by,158,34,"normal") then
    forge.sys.open(M.zip:match("^(.*)\\[^\\]+$"))
  end
  if ui.button("Create ZIP",x+dw-152,by,130,34,"primary",M.job~=nil or included==0) then create() end
  ui.layer=0
end
return M
