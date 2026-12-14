-- Searchable project browser. Only sidebar preferences are written to local app data.
local ui,json=require("ui"),require("forge.json")
local T,g=ui.theme,forge.gfx
local B={}
local GROUPS={
  {"pinned","Pinned"},
  {"widget","Widgets"},
  {"app","Apps & games"},
  {"scene","3D projects"},
  {"sample","Samples & tests"},
  {"other","Other projects"},
}
local function key(p) return p and p.dir:gsub("/","\\"):lower() or "" end
local function clamp(v,a,b) return math.max(a,math.min(b,v)) end
local function kind(p)
  if p.engine~="forge" then return "other" end
  local name=p.name:lower()
  local folder=(p.dir:match("([^\\/]+)[\\/]*$") or ""):lower()
  local sample=(p.cfg or {}).category
  if sample=="sample" or sample=="test" or name:match("^test") or folder:match("^test") or folder:match("^wtest$") or folder:match("^tdtest$") then return "sample" end
  if p.kind=="Widget" then return "widget" end
  if p.kind=="3D Scene" then return "scene" end
  return "app"
end
function B.new(path)
  return setmetatable({file=path or "save:project-sidebar.json",pins={},open={pinned=true},search={text="",focus=false},scroll=0},{__index=B})
end
function B:load()
  local info=forge.fs.info(self.file)
  local raw=info and not info.dir and info.size<128*1024 and forge.fs.read(self.file)
  if not raw then return end
  local ok,data=pcall(json.decode,raw)
  if not ok or type(data)~="table" then return end
  if type(data.selected)=="string" then self.last=data.selected end
  if type(data.pins)=="table" then
    for i,p in ipairs(data.pins) do
      if i>120 then break end
      if type(p)=="string" then self.pins[p]=true end
    end
  end
  for _,group in ipairs(GROUPS) do
    local id=group[1]
    if type(data.open)=="table" and type(data.open[id])=="boolean" then self.open[id]=data.open[id] end
  end
end
function B:save()
  local pins={}
  for path in pairs(self.pins) do pins[#pins+1]=path end
  table.sort(pins)
  return forge.fs.write(self.file,json.encode({pins=pins,open=self.open,selected=self.last or ""}))
end
function B:isPinned(p) return self.pins[key(p)]==true end
function B:togglePin(p)
  if not p then return end
  local k=key(p)
  if self.pins[k] then self.pins[k]=nil else self.pins[k]=true; self.open.pinned=true end
  self.scroll=0
  self:save()
end
function B:remember(p)
  local k=key(p)
  if k~="" and k~=self.last then self.last=k; self:save() end
  return p
end
function B:restore(projects,others)
  for _,group in ipairs({projects,others}) do
    for _,p in ipairs(group) do if key(p)==self.last then return p end end
  end
end
function B:moveFocus(x,y)
  local f=self.field
  if f and not (x>=f.x and x<f.x+f.w and y>=f.y and y<f.y+f.h) then self.search.focus=false end
end
function B:input(t)
  if not self.search.focus then return end
  local s=self.search.text..(t or ""):gsub("[%z\1-\31\127]"," ")
  local n=utf8.len(s)
  if n and n>100 then s=s:sub(1,utf8.offset(s,101)-1) end
  if n then self.search.text=s; self.scroll=0 end
end
function B:query()
  return self.search.text:lower():match("^%s*(.-)%s*$")
end
function B:matches(projects,others)
  local q=self:query()
  if q=="" then return {} end
  local tokens={}
  for word in q:gmatch("%S+") do tokens[#tokens+1]=word end
  local out={}
  for _,list in ipairs({projects,others}) do
    for _,p in ipairs(list) do
      local name=p.name:lower()
      local folder=(p.dir:match("([^\\/]+)[\\/]*$") or ""):lower()
      local haystack=name.." "..folder.." "..p.kind:lower().." "..kind(p)
      local matched=true
      for _,word in ipairs(tokens) do if not haystack:find(word,1,true) then matched=false; break end end
      if matched then out[#out+1]={p=p,rank=name==q and 0 or name:sub(1,#q)==q and 1 or name:find(q,1,true) and 2 or 3} end
    end
  end
  table.sort(out,function(a,b)
    if a.rank~=b.rank then return a.rank<b.rank end
    local an,bn=a.p.name:lower(),b.p.name:lower()
    if an~=bn then return an<bn end
    return key(a.p)<key(b.p)
  end)
  return out
end
function B:key(k,projects,others)
  local search=self.search
  if k=="f" and forge.input.ctrl() then search.focus=true; return end
  if not search.focus then return end
  if k=="escape" then search.text=""; search.focus=false; self.scroll=0
  elseif k=="backspace" then
    local index=utf8.offset(search.text,-1)
    if index then search.text=search.text:sub(1,index-1); self.scroll=0 end
  elseif k=="v" and forge.input.ctrl() then self:input(forge.sys.getClipboard())
  elseif k=="return" then
    local res=self:matches(projects,others)
    if res[1] then search.focus=false; return self:remember(res[1].p) end
  end
end
local function shorten(t,w,font)
  if g.measure(t,font)<=w then return t end
  local n=utf8.len(t)
  if not n then return t end
  for i=1,n do
    local p=utf8.offset(t,-i)
    local s=t:sub(1,p-1).."..."
    if g.measure(s,font)<=w then return s end
  end
  return "..."
end
function B:draw(x,y,w,h,projects,others,selected,icon)
  ui.panel(x,y,w,h,T.panel,0)
  self.field={x=x+12,y=y+33,w=w-52,h=34}
  local f=self.field
  local q=self:query()
  ui.label("PROJECTS",x+13,y+4,w-72,27,13,T.text)
  if q=="" and ui.button("Collapse",x+w-152,y+3,84,28,"ghost") then
    for _,group in ipairs(GROUPS) do if group[1]~="pinned" then self.open[group[1]]=false end end
    self.scroll=0; self:save()
  end
  ui.label(tostring(#projects+#others),x+w-62,y+4,46,27,12,T.dim,"right")
  g.clip(f.x,f.y,f.w,f.h)
  ui.textbox(self.search,f.x,f.y,f.w,f.h,"Find a project...  (Ctrl+F)")
  g.clip()
  if ui.button("x",x+w-36,f.y,26,f.h,"ghost",self.search.text=="") then
    self.search.text,self.search.focus,self.scroll="",true,0; q=""
  end
  local top=y+82
  local viewH=h-82
  local rows={}
  local function row(typ,data,height)
    rows[#rows+1]={type=typ,data=data,height=height}
  end
  if q~="" then
    local results=self:matches(projects,others)
    row("note",("%d match%s"):format(#results,#results==1 and "" or "es"),24)
    for _,r in ipairs(results) do row("item",r.p,37) end
    if #results==0 then row("empty","No projects match. Try a shorter name.",38) end
  else
    local by={pinned={},widget={},app={},scene={},sample={},other={}}
    for _,list in ipairs({projects,others}) do
      for _,p in ipairs(list) do
        local id=kind(p)
        by[id][#by[id]+1]=p
        if self:isPinned(p) then by.pinned[#by.pinned+1]=p end
      end
    end
    for _,group in ipairs(GROUPS) do
      local id,label=group[1],group[2]
      local entries=by[id]
      if #entries>0 or id=="pinned" then
        row("group",{id=id,label=label,count=#entries},40)
        if self.open[id] then
          for _,p in ipairs(entries) do row("item",p,37) end
          if id=="pinned" and #entries==0 then row("empty","Use Pin project to keep it here.",32) end
        end
      end
    end
  end
  local full=8
  for _,r in ipairs(rows) do full=full+r.height end
  local max=math.max(0,full-viewH)
  local inside=ui.active() and ui.inside(x,top,w,viewH)
  if inside and ui.wheelY~=0 then self.scroll=self.scroll-ui.wheelY*56 end
  self.scroll=clamp(self.scroll,0,max)
  local cy=top-self.scroll
  g.clip(x,top,w,viewH)
  local choose
  for _,r in ipairs(rows) do
    if cy+r.height>top and cy<top+viewH then
      if r.type=="group" then
        local group=r.data
        local bx,bw=x+8,w-23
        local hover=inside and ui.inside(bx,cy,bw,r.height-3)
        ui.panel(bx,cy,bw,r.height-4,hover and T.line or T.panel2,7)
        ui.label(self.open[group.id] and "v" or ">",bx+9,cy,18,r.height-4,14,group.id=="pinned" and T.accent or T.dim)
        ui.label(group.label,bx+29,cy,bw-85,r.height-4,14,T.text)
        ui.label(tostring(group.count),bx+bw-62,cy,48,r.height-4,13,T.dim,"right")
        if inside and ui.hit(bx,cy,bw,r.height-3) then
          local opening=not self.open[group.id]
          if group.id~="pinned" and opening then
            for _,entry in ipairs(GROUPS) do if entry[1]~="pinned" then self.open[entry[1]]=false end end
            self.scroll=0
          end
          self.open[group.id]=opening
          self:save()
        end
      elseif r.type=="item" then
        local p=r.data
        local hovered=inside and ui.inside(x+10,cy,w-25,r.height-2)
        local active=p==selected
        if active or hovered then ui.panel(x+10,cy,w-25,r.height-2,active and T.panel2 or "#252a34",7) end
        if active then
          g.color(T.accent); g.rect("fill",x+11,cy+7,3,r.height-15,2)
        end
        icon(p.icon,x+20,cy+6,24,T.line,p.name:sub(1,1):upper())
        local subtitle=q~="" and p.kind or ""
        local tail=subtitle~="" and math.floor(g.measure(subtitle,11))+26 or 14
        if self:isPinned(p) then tail=tail+18 end
        ui.label(shorten(p.name,w-60-tail,14),x+53,cy,w-60-tail,r.height-2,14,T.text)
        if subtitle~="" then ui.label(subtitle,x+w-tail,cy,tail-12,r.height-2,11,T.dim) end
        if self:isPinned(p) then ui.label("*",x+w-31,cy,15,r.height-2,15,T.accent) end
        if inside and ui.hit(x+10,cy,w-25,r.height-2) then choose=self:remember(p); self.search.focus=false end
      else
        ui.label(r.data,x+18,cy,w-31,r.height,13,T.dim)
      end
    end
    cy=cy+r.height
  end
  g.clip()
  if max>0 then
    local handle=math.max(18,viewH*viewH/full)
    g.color(T.line); g.rect("fill",x+w-8,top,4,viewH,2)
    g.color(T.dim); g.rect("fill",x+w-8,top+(viewH-handle)*self.scroll/max,4,handle,2)
  end
  return choose
end
return B