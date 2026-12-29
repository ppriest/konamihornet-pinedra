local f=io.open(os.getenv("CORE_OUT").."/gun.txt","w"); local m=manager.machine; local p=m.devices[":maincpu"].spaces["program"]; local g=m.devices[":gn680"].spaces["program"]; local pc=m.devices[":maincpu"].state["PC"]; local gp=m.devices[":gn680"].state["PC"]
gs={}; local n,fr=0,0
local function on(k,s,name,a,b,st) gs[#gs+1]=s["install_"..k.."_tap"](s,a,b,name..k,function(o,d,mk) if n<400000 then n=n+1; f:write(string.format("%d %.6f %s %s %x %x %x pc %x\n",fr,m.time:as_double(),name,k,o,d,mk,st.value)) end end) end
on("read",p,"ppc",0x74080000,0x7408000f,pc); on("write",p,"ppc",0x74080000,0x7408000f,pc)
on("read",g,"gun",0x400000,0x40000f,gp); on("write",g,"gun",0x400000,0x40000f,gp); on("write",g,"gun",0x300000,0x30000f,gp)
local held={}
gsub=emu.add_machine_frame_notifier(function() fr=fr+1
 for a,port,mask,len in (os.getenv("CORE_EVENTS") or ""):gmatch("(%d+):(%w+):(%x+):(%d+)") do a=tonumber(a); if fr==a or fr==a+tonumber(len) then m.ioport.ports[":"..port]:field(tonumber(mask,16)):set_value(fr==a and 1 or 0) end end
 if fr>=tonumber(os.getenv("CORE_TO")) then f:close(); print("PLAIN_DONE"); m:exit() end end)
