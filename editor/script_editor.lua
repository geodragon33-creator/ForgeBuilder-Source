-- Native Lua editing for Forge Editor. Project scripts are never executed here.
local ui,g=require("forge.ui"),forge.gfx
local T=ui.theme
local M={}
local MAX=640*1024
local function join(a,b) return a:gsub("[\\/]+$","").."\\"..b end
local function clamp(v,a,b) return math.max(a,math.min(b,v)) end
local function clean(text)
  return text:gsub("\r\n","\n"):gsub("\r","\n")
end
local function split(text)
  local out={}
  for l in (text.."\n"):gmatch("(.-)\n") do out[#out+1]=l end
  return out
end
-- Split text into lines and remember each line's own ending ("\r\n", "\n" or "\r"),
-- so saving a file with mixed endings doesn't rewrite lines you didn't touch.
local function parse(text)
  local lines,eols,i={},{},1
  while true do
    local s=text:find("[\r\n]",i)
    if not s then lines[#lines+1]=text:sub(i); break end
    local e=s
    if text:sub(s,s)=="\r" and text:sub(s+1,s+1)=="\n" then e=s+1 end
    lines[#lines+1]=text:sub(i,s-1)
    eols[#lines]=text:sub(s,e)
    i=e+1
  end
  return lines,eols
end
local function copy(t) local o={} for k,v in pairs(t) do o[k]=v end return o end
local function nextPos(l,c) return utf8.offset(l,2,c) or #l+1 end
local function prevPos(l,c) return c>1 and (utf8.offset(l,-1,c) or 1) or 1 end
local function less(ar,ac,br,bc) return ar<br or ar==br and ac<bc end
local function selected(b)
  if not b.ar or (b.ar==b.r and b.ac==b.c) then return nil end
  if less(b.r,b.c,b.ar,b.ac) then return b.r,b.c,b.ar,b.ac end
  return b.ar,b.ac,b.r,b.c
end
local function serialize(b)
  local out={b.bom}
  for i,l in ipairs(b.lines) do
    out[#out+1]=l
    if i<#b.lines then out[#out+1]=b.eols[i] or b.eol end
  end
  return table.concat(out)
end
local function dirty(b)
  return b.changed
end
local function snapshot(b)
  return {text=table.concat(b.lines,"\n"),eols=copy(b.eols),r=b.r,c=b.c}
end
local function restore(b,snap)
  b.lines,b.eols,b.r,b.c=split(snap.text),copy(snap.eols),snap.r,snap.c
  b.ar,b.ac,b.goal,b.follow,b.changed=nil,nil,nil,true,true
  b.group=nil
  b.changed=serialize(b)~=b.original
end
local function boundedPush(t, item)
  t[#t+1]=item
  if #t>200 then table.remove(t,1) end
end
-- group: "type" or "del" lets a run of typing (or of Backspace/Delete) undo as one step
local function replace(b,text,group)
  text=clean(text):gsub("%z","")
  if not utf8.len(text) then return false end
  local ar,ac,br,bc=selected(b)
  if not ar then ar,ac,br,bc=b.r,b.c,b.r,b.c end
  local current=table.concat(b.lines,"\n")
  local removed=bc-ac
  if ar~=br then
    removed=#b.lines[ar]-ac+1+bc
    for i=ar+1,br-1 do removed=removed+#b.lines[i]+1 end
  end
  if #current-removed+#text>MAX then return false end
  if ar==br and ac==bc and text=="" then return true end
  local merge=group and b.group==group and b.groupR==b.r and b.groupC==b.c
  if not merge then boundedPush(b.undo,{text=current,eols=copy(b.eols),r=b.r,c=b.c}) end
  b.redo={}
  local lead,tail=b.lines[ar]:sub(1,ac-1),b.lines[br]:sub(bc)
  local insert=split(text)
  local endcol=#insert[#insert]+1+(#insert==1 and #lead or 0)
  insert[1]=lead..insert[1]; insert[#insert]=insert[#insert]..tail
  local lines,eols={},{}
  for i=1,ar-1 do lines[#lines+1]=b.lines[i]; eols[#lines]=b.eols[i] end
  for k,l in ipairs(insert) do
    lines[#lines+1]=l
    -- new line breaks use the file's main style; the last piece keeps line br's ending
    if k<#insert then eols[#lines]=b.eol else eols[#lines]=b.eols[br] end
  end
  for i=br+1,#b.lines do lines[#lines+1]=b.lines[i]; eols[#lines]=b.eols[i] end
  b.lines,b.eols,b.r,b.c=lines,eols,ar+#insert-1,endcol
  b.ar,b.ac,b.goal,b.follow=nil,nil,nil,true
  b.group,b.groupR,b.groupC=group,b.r,b.c
  b.changed=serialize(b)~=b.original
  return true
end
local function selectText(b)
  local ar,ac,br,bc=selected(b)
  if not ar then return nil end
  if ar==br then return b.lines[ar]:sub(ac,bc-1) end
  local out={b.lines[ar]:sub(ac)}
  for i=ar+1,br-1 do out[#out+1]=b.lines[i] end
  out[#out+1]=b.lines[br]:sub(1,bc-1)
  return table.concat(out,"\n")
end
local function cols(s) return utf8.len((s:gsub("\t","    "))) or #s end
local function column(line,n)
  local i,k=1,0
  while i<=#line do
    local w=line:byte(i)==9 and 4 or 1
    if n<k+w/2 then return i end
    k,i=k+w,nextPos(line,i)
  end
  return #line+1
end

local skip={assets=true,models=true,build=true,dist=true,export=true,exports=true,vendor=true,thirdparty=true,backups=true,node_modules=true}
function M.new(root)
  return setmetatable({root=root,buffers={},files={},list={},notice="Select a Lua file to edit."},{__index=M})
end
function M:refresh()
  local files,dirs={},0
  local function walk(base,depth)
    dirs=dirs+1
    if dirs>75 or #files>=180 then return end
    local entries=forge.fs.list(base=="" and self.root or join(self.root,base))
    table.sort(entries,function(a,b) return a.name:lower()<b.name:lower() end)
    for _,e in ipairs(entries) do
      if #files>=180 then break end
      local n=e.name
      if n:sub(1,1)~="." and not n:find("[\\/:]") then
        local rel=base=="" and n or join(base,n)
        if e.dir then
          if depth<5 and not skip[n:lower()] then walk(rel,depth+1) end
        elseif n:lower():match("%.lua$") and not n:lower():match("%.scene%.lua$") then
          files[#files+1]=rel
        end
      end
    end
  end
  walk("",0)
  local function rank(p)
    if p=="main.lua" then return 0 elseif p=="project.lua" then return 1 end
    return 2
  end
  table.sort(files,function(a,b) return rank(a)==rank(b) and a:lower()<b:lower() or rank(a)<rank(b) end)
  self.files=files
  self.list.pick=nil
  for i,rel in ipairs(files) do if rel==self.current then self.list.pick=i end end
end
function M:open(rel,reload)
  if type(rel)~="string" or rel:match("^[\\/]") or rel:find("[:%z\1-\31/]") then return false end
  for part in rel:gmatch("[^\\]+") do if part:match("[%. ]$") then return false end end
  local full=join(self.root,rel)
  local b=not reload and self.buffers[rel] or nil
  if not b then
    local info=forge.fs.info(full)
    local raw=info and not info.dir and info.size<=MAX and forge.fs.read(full)
    if not raw then self.notice="Can't open "..rel.." (unavailable or larger than 640 KiB)."; return false end
    local bom=raw:sub(1,3)=="\239\187\191" and raw:sub(1,3) or ""
    local text=raw:sub(#bom+1)
    if text:find("%z") or not utf8.len(text) then self.notice="This editor only opens UTF-8 Lua text."; return false end
    local lines,eols=parse(text)
    local count={}
    for _,e in pairs(eols) do count[e]=(count[e] or 0)+1 end
    local main,mixed="\n",0
    for e,n in pairs(count) do mixed=mixed+1; if n>(count[main] or 0) then main=e end end
    b={lines=lines,eols=eols,r=1,c=1,top=1,left=0,undo={},redo={},original=raw,bom=bom,
      eol=main,mixed=mixed>1,changed=false}
    self.buffers[rel]=b
  end
  self.current=rel; self.buffer=b; self.notice=rel; self.confirm=nil; self.drag=false
  for i,file in ipairs(self.files) do if file==rel then self.list.pick=i end end
  return true
end
function M:goTo(rel,line)
  rel=rel:gsub("/","\\")
  if not self:open(rel) then return false end
  local b=self.buffer
  b.r,b.c=clamp(tonumber(line) or 1,1,#b.lines),1
  b.problem,b.follow,b.ar,b.ac,b.goal=b.r,true,nil,nil,nil
  self.notice=rel..":"..b.r.."  (from project output)"
  return true
end
function M:enter()
  self:refresh()
  if not self.buffer then
    local first=self.files[1]
    local meta=forge.fs.info(join(self.root,"project.lua"))
    -- Prefer the configured entry in standard literal manifests without running the file.
    local config=meta and not meta.dir and meta.size<65536 and forge.fs.read(join(self.root,"project.lua"))
    local entry=config and (config:match('main%s*=%s*"([^"\r\n]+)"') or config:match("main%s*=%s*'([^'\r\n]+)'"))
    if entry then
      entry=entry:gsub("/","\\")
      for _,file in ipairs(self.files) do if file:lower()==entry:lower() then first=file; break end end
    end
    if first then self:open(first) end
  end
end
function M:check()
  local b=self.buffer
  if not b then return end
  local text=table.concat(b.lines,"\n")
  if self.current=="project.lua" then text=text:gsub("^#![^\n]*","",1) end
  local chunk,err=load(text,"@"..self.current,"t",{})
  if chunk then self.notice="Lua syntax looks good. No code was run."; b.problem=nil; return true end
  local line,detail=err:match(":(%d+): (.*)")
  b.problem=tonumber(line)
  if b.problem then
    b.r,b.c=clamp(b.problem,1,#b.lines),1; b.follow=true
    b.ar,b.ac=nil,nil
  end
  self.notice=self.current..(line and ":"..line or "").."  "..(detail or err)
  return false
end
function M:save()
  local b=self.buffer
  if not b or not dirty(b) then self.notice="No unsaved changes in this script."; return true end
  local full=join(self.root,self.current)
  local info=forge.fs.info(full)
  local live=info and not info.dir and info.size<=MAX*2 and forge.fs.read(full)
  if live~=b.original then
    self.notice="The file changed on disk. Copy your edits or save in the other editor; use Reload to discard this buffer."
    return false
  end
  local data=serialize(b)
  local sum=5381
  local key=self.root.."\\"..self.current
  for i=1,#key do sum=(sum*33+key:byte(i))%4294967296 end
  local previous=("save:script-recovery/%08x.bak"):format(sum)
  local existing=forge.fs.write(previous,b.original)
  if not existing or forge.fs.read(previous)~=b.original then self.notice="Could not make a recovery copy. Nothing was written."; return false end
  local ok=forge.fs.write(full,data)
  if not ok or forge.fs.read(full)~=data then self.notice="Could not verify the save. The prior version is in the editor recovery folder: "..join(forge.fs.saveDir(),"script-recovery"); return false end
  b.original,b.changed=data,false
  self.notice="Saved "..self.current
  return true
end
function M:type(text)
  local b=self.buffer
  if not b then return end
  local group="type"
  if text:find("[\r\n]") or text:find("^%s") or selected(b) then group=nil end
  self:input(text,group)
end
function M:hasChanges()
  for _,b in pairs(self.buffers) do if dirty(b) then return true end end
  return false
end
function M:openUnsaved()
  if self.buffer and dirty(self.buffer) then return end
  for f,b in pairs(self.buffers) do if dirty(b) then self:open(f); return end end
end
function M:input(text,group)
  if not self.buffer then return end
  self.confirm=nil
  if not replace(self.buffer,text,group) then self.notice="This edit is too large or is not valid UTF-8." end
end
function M:key(k,ctrl,shift)
  local b=self.buffer
  if not b then return end
  self.confirm=nil
  if ctrl then
    if k=="s" then self:save()
    elseif k=="a" then b.ar,b.ac,b.r,b.c,b.follow=1,1,#b.lines,#b.lines[#b.lines]+1,true
    elseif k=="c" or k=="x" then
      local text=selectText(b)
      if text then forge.sys.setClipboard(text); if k=="x" then self:input("") end end
    elseif k=="v" then self:input(forge.sys.getClipboard() or "")
    elseif k=="z" or k=="y" then
      local redo=k=="y" or shift
      local from,to=redo and b.redo or b.undo,redo and b.undo or b.redo
      if #from>0 then boundedPush(to,snapshot(b)); restore(b,table.remove(from)) end
    end
    return
  end
  if k=="return" then self:input("\n"..(b.lines[b.r]:sub(1,b.c-1):match("^[ \t]*") or "")); return end
  if k=="tab" then self:input("    "); return end
  if k=="backspace" or k=="delete" then
    local group=not selected(b) and "del" or nil
    if not selected(b) then
      local l=b.lines[b.r]
      if k=="backspace" and b.c>1 then b.ar,b.ac=b.r,prevPos(l,b.c)
      elseif k=="backspace" and b.r>1 then b.ar,b.ac=b.r-1,#b.lines[b.r-1]+1
      elseif k=="delete" and b.c<=#l then b.ar,b.ac=b.r,nextPos(l,b.c)
      elseif k=="delete" and b.r<#b.lines then b.ar,b.ac=b.r+1,1 end
    end
    self:input("",group); return
  end
  local vertical=k=="up" or k=="down" or k=="pageup" or k=="pagedown"
  if not vertical and not ({left=true,right=true,home=true,["end"]=true})[k] then return end
  local ar,ac,br,bc=selected(b)
  if not shift and ar and (k=="left" or k=="right") then
    if k=="left" then b.r,b.c=ar,ac else b.r,b.c=br,bc end
    b.ar,b.ac,b.goal,b.follow=nil,nil,nil,true
    return
  end
  if shift then b.ar,b.ac=b.ar or b.r,b.ac or b.c else b.ar,b.ac=nil,nil end
  local l=b.lines[b.r]
  if vertical then
    b.goal=b.goal or cols(l:sub(1,b.c-1))
    local offset=({up=-1,down=1,pageup=-18,pagedown=18})[k]
    b.r=clamp(b.r+offset,1,#b.lines)
    b.c=column(b.lines[b.r],b.goal)
  elseif k=="left" and b.c>1 then b.c=prevPos(l,b.c)
  elseif k=="left" and b.r>1 then b.r,b.c=b.r-1,#b.lines[b.r-1]+1
  elseif k=="right" and b.c<=#l then b.c=nextPos(l,b.c)
  elseif k=="right" and b.r<#b.lines then b.r,b.c=b.r+1,1
  elseif k=="home" then b.c=1
  elseif k=="end" then b.c=#l+1
  end
  if not vertical then b.goal=nil end
  b.follow=true
end
local keywords={}
for word in ("and break do else elseif end false for function goto if in local nil not or repeat return then true until while"):gmatch("%w+") do keywords[word]=true end
local function paint(line,x,y,ch)
  local i=1
  while i<=#line do
    local part=line:sub(i)
    local tok,color
    if part:sub(1,2)=="--" then tok,color=part,"#8292a1"
    else
      tok=part:match("^[%a_][%w_]*")
      if tok then color=keywords[tok] and "#f0aa74" or tok=="forge" and "#8fd6e8" or T.text
      else
        tok=part:match("^%d[%w.]*")
        if tok then color="#bbaafd"
        else
          local q=part:sub(1,1)
          if q=='"' or q=="'" then
            local j=2
            while j<=#part do
              local c=part:sub(j,j)
              if c=="\\" then j=j+2 elseif c==q then j=j+1; break else j=j+1 end
            end
            tok,color=part:sub(1,j-1),"#a6d8a6"
          else
            tok=part:match("^ +") or line:sub(i,nextPos(line,i)-1)
            color=T.text
          end
        end
      end
    end
    if tok:find("%S") then g.color(color); g.text(tok,x,y,15) end
    x=x+cols(tok)*ch
    i=i+#tok
  end
end

function M:draw(w,h,y,run)
  local b=self.buffer
  local sidebar,tools,foot=276,48,40
  local top=y+tools
  local eh=h-top-foot
  local codeX=sidebar+76
  local regular="#181b23"
  g.color(regular); g.rect("fill",0,y,w,h-y)
  g.color(T.panel); g.rect("fill",0,y,w,tools)
  ui.label("LUA FILES",16,y+8,130,32,{size=13,color=T.accent})
  if ui.button("Refresh",140,y+8,108,32,{style="ghost"}) then self:refresh() end
  ui.label((self.current or "No script open")..(b and dirty(b) and "  *" or ""),sidebar+16,y+7,w-sidebar-450,34,{size=16,color=T.text})
  if b and ui.button("Check Lua",w-460,y+8,102,32) then self:check() end
  if b and ui.button(self.confirm and "Discard edits?" or "Reload",w-350,y+8,116,32,{style="ghost"}) then
    if not dirty(b) or self.confirm then self:open(self.current,true) else self.confirm=true; self.notice="Click Discard edits? to reload this file from disk." end
  end
  if b and ui.button("Save",w-226,y+8,92,32,{style=dirty(b) and "primary" or "ghost"}) then self:save() end
  if run and ui.button("Run project",w-126,y+8,112,32,{style="normal"}) then run() end

  g.color(T.panel); g.rect("fill",0,top,sidebar,eh)
  local pick=ui.list(self.list,"pick",self.files,10,top+10,sidebar-20,eh-20,{
    itemHeight=30,
    draw=function(file,fx,fy,fw,fh,sel)
      local name=(self.buffers[file] and dirty(self.buffers[file]) and "*  " or "")..file
      if #name>32 then
        local pos=utf8.offset(name,-29)
        if pos then name="..."..name:sub(pos) end
      end
      ui.label(name,fx,fy,fw,fh,{size=14,color=sel and T.accent or T.text})
    end
  })
  if pick and self.list.pick then
    local old=self.current
    if not self:open(self.files[self.list.pick]) then
      self.list.pick=nil
      for i,file in ipairs(self.files) do if file==old then self.list.pick=i end end
    end
  end
  b=self.buffer
  if b then
    local rh,fs=21,15
    local fontRoot=forge.sys.env("SystemRoot") or "C:\\Windows"
    local font=join(fontRoot,"Fonts\\consola.ttf")
    if forge.fs.exists(font) then g.font(font) end
    local ch=g.measure("0000000000",fs)/10
    if ch<=0 then ch=8 end
    local visible=math.max(1,math.floor(eh/rh))
    local room=math.max(8,math.floor((w-codeX-16)/ch))
    local mx,my=forge.input.mouse()
    local hover=ui.hover(sidebar,top,w-sidebar,eh)
    local _,wy=forge.input.wheel()
    if hover and wy~=0 then
      if forge.input.shift() then b.left=math.max(0,b.left-math.floor(wy*7))
      else b.top=clamp(b.top-math.floor(wy*4),1,math.max(1,#b.lines-visible+1)) end
    end
    local pos=cols(b.lines[b.r]:sub(1,b.c-1))
    if b.follow then
      if b.r<b.top then b.top=b.r elseif b.r>=b.top+visible then b.top=b.r-visible+1 end
      if pos<b.left then b.left=pos elseif pos>b.left+room-2 then b.left=pos-room+2 end
      b.follow=false
    end
    if hover and forge.input.mousePressed(1) and mx>=codeX-5 then
      local r=clamp(b.top+math.floor((my-top)/rh),1,#b.lines)
      local c=column(b.lines[r],b.left+(mx-codeX)/ch)
      if forge.input.shift() then b.ar,b.ac=b.ar or b.r,b.ac or b.c else b.ar,b.ac=r,c end
      b.r,b.c,b.goal=r,c,nil
      self.drag=true
    elseif not forge.input.isMouseDown(1) then self.drag=false
    elseif self.drag and hover then
      b.r=clamp(b.top+math.floor((my-top)/rh),1,#b.lines)
      b.c=column(b.lines[b.r],b.left+(mx-codeX)/ch)
    end
    local ar,ac,br,bc=selected(b)
    g.clip(sidebar,top,w-sidebar,eh)
    for r=b.top,math.min(#b.lines,b.top+visible-1) do
      local ty=top+(r-b.top)*rh
      local line=b.lines[r]
      if r==b.r then g.color("#252b36"); g.rect("fill",sidebar,ty,w-sidebar,rh) end
      if b.problem==r then g.color("#8d4e42"); g.rect("fill",sidebar,ty,4,rh) end
      g.color(r==b.r and T.text or "#8993a3")
      g.text(tostring(r),sidebar+12,ty+2,fs)
      g.clip(codeX,top,w-codeX-10,eh)
      if ar and r>=ar and r<=br then
        local a=r==ar and cols(line:sub(1,ac-1)) or 0
        local z=r==br and cols(line:sub(1,bc-1)) or cols(line)+1
        if z>a then g.color("#3b4b70"); g.rect("fill",codeX+(a-b.left)*ch,ty,(z-a)*ch,rh) end
      end
      local from=column(line,b.left)
      local untilByte=column(line,b.left+room+2)
      local shown=line:sub(from,untilByte-1):gsub("\t","    ")
      local startCol=cols(line:sub(1,from-1))
      paint(shown,codeX+(startCol-b.left)*ch,ty+2,ch)
      if r==b.r then
        local cursor=cols(line:sub(1,b.c-1))
        g.color("#f3a55c"); g.rect("fill",codeX+(cursor-b.left)*ch,ty+2,2,rh-4)
      end
      g.clip(sidebar,top,w-sidebar,eh)
    end
    g.clip()
    g.font(nil)
  else
    ui.label("Choose a Lua file on the left.",sidebar+30,top+20,w-sidebar-60,32,{size=16,color=T.dim})
  end
  g.color(T.panel); g.rect("fill",0,h-foot,w,foot)
  ui.label(self.notice or "",16,h-foot,w-330,foot,{size=13,color=T.text})
  if b then
    local info=("Ln %d, Col %d   |   %s   |   Ctrl+S Save"):format(b.r,cols(b.lines[b.r]:sub(1,b.c-1))+1,b.mixed and "Mixed endings (kept)" or b.eol=="\r\n" and "CRLF" or b.eol=="\r" and "CR" or "LF")
    ui.label(info,w-304,h-foot,292,foot,{size=13,color=T.dim,align="right"})
  end
end
return M