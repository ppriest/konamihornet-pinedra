-- Per-frame traffic across the PPC's device boundary (gradius4), and the PPC/SHARC handshake.
-- CORE_OUT, CORE_END, CORE_START (first frame logged), CORE_PLAY=1 (coin up and play),
-- CORE_DUMPS "frame,..." (work RAM dumps), CORE_SR (PC samples a second).
local OUT, ENDF = os.getenv("CORE_OUT"), tonumber(os.getenv("CORE_END"))
local STARTF, PLAY = tonumber(os.getenv("CORE_START")), os.getenv("CORE_PLAY") == "1"
local SR = tonumber(os.getenv("CORE_SR") or "4000")
local m = manager.machine
local ppc = m.devices[":maincpu"].spaces["program"]
local dsp = m.devices[":dsp1"].spaces["data"]
local dumps = {}
for s in (os.getenv("CORE_DUMPS") or ""):gmatch("%d+") do dumps[tonumber(s)] = true end
core_taps = {}
local frame, C, names, polls, ev = 0, {}, {}, {}, nil
local function now() return m.time:as_double() end
local t0 = 0
local function bytes(mk) local n = 0; for b = 0, 3 do if (mk >> (b*8)) & 0xff ~= 0 then n = n + 1 end end; return n end
local function region(name, sp, a, b, fn_r, fn_w)
    for _, k in ipairs({ "rn", "rb", "wn", "wb" }) do names[#names+1] = name .. "_" .. k; C[name .. "_" .. k] = 0 end
    core_taps[#core_taps+1] = sp:install_read_tap(a, b, name .. "r", function(o, d, mk)
        C[name.."_rn"] = C[name.."_rn"] + 1; C[name.."_rb"] = C[name.."_rb"] + bytes(mk); if fn_r then fn_r(o, d, mk) end end)
    core_taps[#core_taps+1] = sp:install_write_tap(a, b, name .. "w", function(o, d, mk)
        C[name.."_wn"] = C[name.."_wn"] + 1; C[name.."_wb"] = C[name.."_wb"] + bytes(mk); if fn_w then fn_w(o, d, mk) end end)
end
for _, k in ipairs({ "flips", "irq1", "comm_poll", "comm_new", "sh_at_flip" }) do names[#names+1] = k; C[k] = 0 end
local bank, last_comm, wsince = -1, -1, 0
local function log(...) if frame >= STARTF then ev:write(string.format("%d %.1f ", frame, (now()-t0)*1e6), string.format(...), "\n") end end
region("k037reg", ppc, 0x74000000, 0x740000ff)
region("k037sram", ppc, 0x74020000, 0x7403ffff)
region("k037char", ppc, 0x74040000, 0x7407ffff)
region("shared", ppc, 0x78000000, 0x7800ffff, nil, function(o, d, mk) wsince = wsince + bytes(mk) end)
region("comm", ppc, 0x780c0000, 0x780c0003,
    function(o, d, mk) if d == last_comm then C.comm_poll = C.comm_poll + 1 else C.comm_new = C.comm_new + 1; last_comm = d; log("ppc_sees %08x", d) end end,
    function(o, d, mk)
        if mk & 0xff000000 ~= 0 then
            local b = (d >> 24) & 1
            if b ~= bank then C.flips = C.flips + 1; bank = b end
            if (d >> 26) & 1 == 1 then C.irq1 = C.irq1 + 1 end
        end
        log("ppc_comm %08x %08x after %d", d, mk, wsince); wsince = 0
    end)
region("sysreg", ppc, 0x7d000000, 0x7d01ffff)
region("nvram", ppc, 0x7d020000, 0x7d021fff)
region("snd", ppc, 0x7d030000, 0x7d03000f)
region("datarom", ppc, 0x7e000000, 0x7e7fffff)
region("dshared", dsp, 0x0400000, 0x041ffff)
region("dcomm", dsp, 0x3400000, 0x34000ff, nil, function(o, d, mk) log("dsp_comm %x %08x", o & 0xff, d) end)
ev = io.open(OUT .. "/events.txt", "w")
local csv = io.open(OUT .. "/iface.csv", "w")
table.sort(names); csv:write("frame,idle,work,", table.concat(names, ","), "\n")
local pcs, idle, work, st = {}, 0, 0, m.devices[":maincpu"].state["CURPC"]
local isidle = true
local HELP = { {0x80205F74,0x80205F97},{0x80209414,0x80209417},{0x80213340,0x80213457},{0x80213734,0x802137DF},{0x802136BC,0x802136FF},{0x8021303C,0x8021304F},{0x8020964C,0x802096C7} }
core_co = coroutine.wrap(function() while true do emu.wait(1/SR)
    local pc = st.value
    if pc >= 0x802024D4 and pc <= 0x8020253F then isidle = true else
        local h = false; for _, r in ipairs(HELP) do if pc >= r[1] and pc <= r[2] then h = true end end
        if not h then isidle = false end end
    if isidle then idle = idle + 1 else work = work + 1; if frame >= STARTF then pcs[pc] = (pcs[pc] or 0) + 1 end end
end end)
local function field(p, k) return m.ioport.ports[p]:field(k) end
local rng = 12345
local function rand(n) rng = (rng * 1103515245 + 12345) & 0x7fffffff; return rng % n end
local dir_until, held = 0, {}
local function press(p, k, n) field(p, k):set_value(1); held[#held+1] = { p, k, frame + n } end
core_sub = emu.add_machine_frame_notifier(function()
    if frame >= STARTF then
        local r = {}; for _, n in ipairs(names) do r[#r+1] = tostring(C[n]) end
        csv:write(frame, ",", idle, ",", work, ",", table.concat(r, ","), "\n")
    end
    for _, n in ipairs(names) do C[n] = 0 end
    idle, work = 0, 0; frame = frame + 1; t0 = now()
    for i = #held, 1, -1 do if frame >= held[i][3] then field(held[i][1], held[i][2]):set_value(0); table.remove(held, i) end end
    if PLAY and frame >= STARTF - 100 then
        local q = frame - (STARTF - 100)
        if q % 600 == 0 then press(":IN2", 0x80, 4) end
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
    if dumps[frame] then
        local f = io.open(string.format("%s/wram_%d.bin", OUT, frame), "wb"); f:write(ppc:read_range(0, 0x3fffff, 8)); f:close()
        m.video:snapshot()
    end
    if frame >= ENDF then
        csv:close(); ev:close()
        local f = io.open(OUT .. "/pcs.txt", "w"); for p, n in pairs(pcs) do f:write(string.format("%x %d\n", p, n)) end; f:close()
        print("IFACE_OK"); m:exit()
    end
end)
core_co()
