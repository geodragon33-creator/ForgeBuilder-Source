-- Read-only diagnostics for the Forge project selected in the Hub.
local M = {}
local MAX_FILE, MAX_TOTAL = 384*1024, 8*1024*1024
local MAX_SCRIPTS, MAX_DIRS, MAX_DEPTH, MAX_FINDINGS = 160, 64, 5, 36
local ignored = {assets=true, build=true, dist=true, export=true, exports=true,
  node_modules=true, vendor=true, thirdparty=true, backups=true}
local function join(a,b) return a:gsub("[\\/]+$","") .. "\\" .. b end
local function plain(s) return tostring(s or ""):gsub("[%z\1-\31\127]"," "):sub(1,360) end

local function localPath(s)
  if type(s)~="string" or s=="" or s:match("^[\\/]") or s:find("[:%z\1-\31]") then return nil end
  local out={}
  for part in s:gmatch("[^\\/]+") do
    if part==".." then return nil end
    if part~="." then
      if part:match("[%. ]$") then return nil end
      local stem=part:upper():match("^[^%.]+")
      if stem=="CON" or stem=="PRN" or stem=="AUX" or stem=="NUL" or
          (stem and (stem:match("^COM[1-9]$") or stem:match("^LPT[1-9]$"))) then return nil end
      out[#out+1]=part
    end
  end
  if #out==0 then return nil end
  return table.concat(out,"\\")
end

function M.scan(p, step)
  if not p or p.engine~="forge" then return "Select a Forge project in the Hub first." end
  step=step or function() end
  local fs=forge.fs
  local findings, seen, tested, bytes, skipped, dirs, trimmed = {}, {}, 0, 0, 0, 0, 0
  local limited=false
  local latestLog, logNote
  local function add(kind, file, message, hint)
    if #findings>=MAX_FINDINGS then trimmed=trimmed+1; return end
    findings[#findings+1]=kind.."  |  "..plain(file).."\n"..plain(message).."\nTry: "..hint
  end
  local function syntax(file, info, isEntry)
    if seen[file:lower()] then return end
    seen[file:lower()]=true
    if not info or info.dir then return end
    if tested>=MAX_SCRIPTS or bytes+info.size>MAX_TOTAL then limited=true; return end
    if info.size>MAX_FILE then skipped=skipped+1; return end
    local text=fs.read(join(p.dir,file))
    if not text then add("Check",file,"Could not read this Lua file.","Check the file permissions and scan again."); return end
    bytes, tested=bytes+#text,tested+1
    text=text:gsub("^\239\187\191","")
    text=text:gsub("^#[^\n]*","",1)   -- same rules as Forge and Lua's loader
    local chunk,err=load(text,"@"..file,"t",{})
    if not chunk then
      local line,detail=tostring(err):match(":(%d+): (.*)")
      local hint=(detail or ""):find("near <eof>",1,true)
        and "Check for an unclosed block, string or bracket before the end of the file."
        or "Open this file at the reported line and check the code around it."
      add("Error",file..(line and ":"..line or ""),detail or err,hint)
    end
    step()
  end
  local manifest=fs.info(join(p.dir,"project.lua"))
  if not manifest or manifest.dir then
    add("Error","project.lua","Project settings file not found.","Restore project.lua and refresh Forge Hub.")
  else
    syntax("project.lua",manifest)
  end
  local cfg=p.cfg or {}
  local function configured(label,value,required)
    if not required and (value==nil or value=="") then return end
    local file=localPath(value)
    if not file then
      add("Check","project.lua",label.." is not a project-relative file.","Use a file path inside this project, then refresh Forge Hub.")
      return
    end
    local info=fs.info(join(p.dir,file))
    if not info or info.dir then
      add(required and "Error" or "Check",file,"Configured "..label.." was not found.",
        "Restore the file or correct the "..label.." path in project.lua.")
    elseif required then syntax(file,info,true) end
  end
  configured("entry script",cfg.main==nil and "main.lua" or cfg.main,true)
  configured("icon",cfg.icon,false)
  configured("font",cfg.font,false)

  local function walk(dir,depth)
    if limited then return end
    dirs=dirs+1
    if dirs>MAX_DIRS then limited=true; return end
    local root=dir=="" and p.dir or join(p.dir,dir)
    local entries=fs.list(root)
    table.sort(entries,function(a,b) return a.name:lower()<b.name:lower() end)
    for index,e in ipairs(entries) do
      if limited then return end
      if index%50==0 then step() end
      local name=e.name
      if localPath(name) and name:sub(1,1)~="." then
        local file=dir=="" and name or join(dir,name)
        if e.dir then
          if not ignored[name:lower()] then
            if depth<MAX_DEPTH then step(); walk(file,depth+1) else skipped=skipped+1 end
          end
        elseif name:lower():match("%.lua$") then
          syntax(file,fs.info(join(p.dir,file)))
        end
      end
    end
  end
  walk("",0)
  local path=join(p.dir,".forge\\log.txt")
  local meta=fs.info(path)
  if meta and not meta.dir and meta.size<=MAX_FILE then
    local log=fs.read(path) or ""
    for line in log:gmatch("[^\r\n]+") do
      local l=line:lower()
      if l:find("attempt to",1,true) and (l:find("nil value",1,true) or l:find("nil index",1,true)) then
        latestLog="The log recorded a nil value error. Look for a variable or asset that was not loaded before use."
      elseif l:find("cannot open",1,true) or l:find("could not load image",1,true) then
        latestLog="The log recorded a file or asset loading error. Check relative paths and filenames."
      elseif l:find("stack traceback",1,true) or l:find("lua error",1,true) then
        latestLog=latestLog or "The log recorded a Lua runtime error. Open the project's Log for the file and line."
      end
    end
    if latestLog then logNote="From the last run (may be outdated): "..latestLog end
  elseif meta then logNote="The last run log was too large to check. You can open it from the Hub." end
  local summary=("Checked Lua syntax in %d file%s and verified the configured startup paths."):format(tested,tested==1 and "" or "s")
  if #findings==0 then summary=summary.."\nNo issues found by these checks." end
  if skipped>0 then summary=summary.."\nSkipped "..skipped.." oversized Lua file(s) or deeply nested folder(s)." end
  if limited then summary=summary.."\nReached the scan limit; some files were not checked." end
  local out={summary}
  for _,f in ipairs(findings) do out[#out+1]=f end
  if trimmed>0 then out[#out+1]=trimmed.." more finding(s) not displayed." end
  if logNote then out[#out+1]=logNote end
  out[#out+1]="Checks current source syntax, paths from the last Hub refresh, and common errors in the latest run log. It does not run project code or cover game logic."
  return table.concat(out,"\n\n")
end
return M