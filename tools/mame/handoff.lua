-- Each bank hand-over: what the PPC wrote, whether the SHARC reads anything else, and in what order.
local OUT, ENDF = os.getenv("CORE_OUT"), tonumber(os.getenv("CORE_END"))
local STARTF, PLAY = tonumber(os.getenv("CORE_START")), os.getenv("CORE_PLAY") == "1"
local m = manager.machine
local ppc, dsp = m.devices[":maincpu"].spaces["program"], m.devices[":dsp1"].spaces["data"]
core_taps = {}
local frame = 0
local wr = { [0] = {}, [1] = {} }              -- halfwords the PPC wrote since the bank was last its own
local dspw = { [0] = {}, [1] = {} }
local bank = 0
local z = function() return { ppcw = 0, ppcr = 0, uniq = 0, rd = 0, seq = 0, fresh = 0, stale = 0, own = 0, dw = 0, k037r = 0, icbi = 0, maxw = 0 } end
local c, last = z(), -9
local f = io.open(OUT .. "/handoff.csv", "w")
local keys = { "ppcw", "ppcr", "uniq", "rd", "seq", "fresh", "stale", "own", "dw", "k037r", "maxw" }
f:write("frame,", table.concat(keys, ","), "\n")
core_taps[1] = ppc:install_write_tap(0x78000000, 0x7800ffff, "w", function(o, d, mk)
    local h = (o & 0xfffc) >> 1; c.ppcw = c.ppcw + 1
    if h > c.maxw then c.maxw = h end
    if mk & 0xffff0000 ~= 0 then if not wr[bank][h] then c.uniq = c.uniq + 1 end wr[bank][h] = true; dspw[bank][h] = nil end
    if mk & 0xffff ~= 0 then if not wr[bank][h+1] then c.uniq = c.uniq + 1 end wr[bank][h+1] = true; dspw[bank][h+1] = nil end end)
core_taps[2] = ppc:install_read_tap(0x78000000, 0x7800ffff, "r", function() c.ppcr = c.ppcr + 1 end)
core_taps[3] = ppc:install_read_tap(0x74000000, 0x7407ffff, "k", function() c.k037r = c.k037r + 1 end)
core_taps[4] = ppc:install_write_tap(0x780c0000, 0x780c0003, "c", function(o, d, mk)
    if mk & 0xff000000 ~= 0 then local b = (d >> 24) & 1
        if b ~= bank then bank = b; wr[b] = {} end end end)
core_taps[5] = dsp:install_read_tap(0x400000, 0x41ffff, "dr", function(o)
    local h = o & 0x7fff; c.rd = c.rd + 1
    if h == last + 1 then c.seq = c.seq + 1 end; last = h
    if dspw[bank ~ 1][h] then c.own = c.own + 1 elseif wr[bank ~ 1][h] then c.fresh = c.fresh + 1 else c.stale = c.stale + 1 end end)
core_taps[6] = dsp:install_write_tap(0x400000, 0x41ffff, "dw", function(o) c.dw = c.dw + 1; dspw[bank ~ 1][o & 0x7fff] = true end)
local held = {}
local function press(p, k, n) m.ioport.ports[p]:field(k):set_value(1); held[#held+1] = { p, k, frame + n } end
core_sub = emu.add_machine_frame_notifier(function()
    if frame >= STARTF then local r = {}; for _, k in ipairs(keys) do r[#r+1] = c[k] end; f:write(frame, ",", table.concat(r, ","), "\n") end
    c = z(); frame = frame + 1
    for i = #held, 1, -1 do if frame >= held[i][3] then m.ioport.ports[held[i][1]]:field(held[i][2]):set_value(0); table.remove(held, i) end end
    if PLAY then
        if frame % 600 == 200 then press(":IN2", 0x80, 4) end
        if frame % 600 == 220 or frame % 600 == 280 then press(":IN0", 0x80, 4) end
        if frame % 6 == 0 then press(":IN0", 4, 3) end
        if frame % 90 == 0 then press(":IN0", 1, 3) end end
    if frame >= ENDF then f:close(); print("IFACE_OK"); m:exit() end
end)
