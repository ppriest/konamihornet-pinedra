-- ppcwin.lua with iface.lua's scripted play under it, so a frame here is the same frame in iface.csv
local STARTF, m, frame = 1500, manager.machine, 0
-- CORE_DIPS "Field=Setting;...", set before the game reads them
for name, want in (os.getenv("CORE_DIPS") or ""):gmatch("([^;=]+)=([^;]+)") do
    local done
    for _, port in pairs(m.ioport.ports) do
        local f = port.fields[name]
        if f then for raw, label in pairs(f.settings) do if label == want then f.user_value = raw; done = true end end end
    end
    if not done then error("no DIP setting " .. name) end
end
-- CORE_SAFE=1: the invincibility cheat, to reach later stages
if os.getenv("CORE_SAFE") == "1" then
    local prog, n = m.devices[":maincpu"].spaces["program"], 0
    safe_sub = emu.add_machine_frame_notifier(function() n = n + 1; if n >= STARTF - 100 then prog:write_u8(0x8021708b, 0x18) end end)
end
-- CORE_POKES "frame:address:value,...", hex but for the frame: bytes set in every frame from that one on
if (os.getenv("CORE_POKES") or "") ~= "" then
    local prog, n, list = m.devices[":maincpu"].spaces["program"], 0, {}
    for a, b, c in os.getenv("CORE_POKES"):gmatch("(%d+):(%x+):(%x+)") do list[#list + 1] = { tonumber(a), tonumber(b, 16), tonumber(c, 16) } end
    pokes_sub = emu.add_machine_frame_notifier(function() n = n + 1; for _, p in ipairs(list) do if n >= p[1] then prog:write_u8(p[2], p[3]) end end end)
end
if os.getenv("CORE_PLAY") == "1" then
    local function field(p, k) return m.ioport.ports[p]:field(k) end
    local rng, dir_until, held = 12345, 0, {}
    local function rand(n) rng = (rng * 1103515245 + 12345) & 0x7fffffff; return rng % n end
    local function press(p, k, n) field(p, k):set_value(1); held[#held+1] = { p, k, frame + n } end
    play_sub = emu.add_machine_frame_notifier(function()
        frame = frame + 1
        for i = #held, 1, -1 do if frame >= held[i][3] then field(held[i][1], held[i][2]):set_value(0); table.remove(held, i) end end
        if frame >= STARTF - 100 then
            local q = frame - (STARTF - 100)
            if q % 600 == 0 or (m.ioport.ports[":ANALOG1"] and q % 600 == 10) then press(":IN2", 0x80, 4) end       -- those games take two coins
            -- a wheel and pedals, or guns: new positions now and then
            if m.ioport.ports[":ANALOG1"] and frame % 20 == 0 then
                local function to(k, v) for _, f in pairs(m.ioport.ports[":ANALOG" .. k].fields) do f:set_value(v) end end
                if m.ioport.ports[":ANALOG4"] then to(1, rand(561)); to(2, rand(441)); to(3, rand(561)); to(4, rand(441)) else to(1, 0x200 + rand(0x400)); to(2, rand(5) > 0 and 0x7ff or 0); to(3, rand(8) == 0 and 0x500 or 0) end
            end
            if q % 600 == 20 or q % 600 == 80 then press(":IN0", 0x80, 4) end
            local on = frame % 6 < 3 and 1 or 0
            field(":IN0", 4):set_value(on); field(":IN0", 2):set_value(on)
            if frame >= dir_until then
                for _, b in ipairs({ 0x40, 0x20, 0x10, 8 }) do field(":IN0", b):set_value(0) end
                for _, b in ipairs(({ {0x40}, {0x20}, {0x10}, {8}, {0x40,8}, {0x20,8} })[rand(6)+1]) do field(":IN0", b):set_value(1) end
                dir_until = frame + 20 + rand(60)
            end
            if frame % 90 == 0 then press(":IN0", 1, 3) end
        end
    end)
end
dofile(os.getenv("CORE_PPCWIN"))
