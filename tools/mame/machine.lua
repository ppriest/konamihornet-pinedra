-- Everything that crosses the PPC's and the sound CPU's device boundary from power-on, with the scripted play of
-- play_window.lua (which runs this as CORE_PPCWIN). CORE_OUT/machine.bin: records of 24 bytes, in the order MAME made them:
--   u8 kind, u24 address, u32 mask, u32 data, u32 SRR0, u64 time in 32 MHz clocks.
-- SRR0 (where the interrupted program was) only where the interrupt routines look first: writes to 0x7D010004, reads of IN2.
local out, last = os.getenv("CORE_OUT"), tonumber(os.getenv("CORE_FRAMES"))
local m = manager.machine
local ppc, dsp = m.devices[":maincpu"].spaces["program"], m.devices[":dsp1"].spaces["data"]
local snd = m.devices[":audiocpu"].spaces["program"]
local f, buf, n, frame = assert(io.open(out .. "/machine.bin", "wb")), {}, 0, 0
local pack = string.pack
local srr0 = m.devices[":maincpu"].state["SRR0"]
local function put(kind, a, mask, d)
    n = n + 1
    buf[n] = pack("<I4I4I4I4I8", kind | (a & 0xffffff) << 8, mask & 0xffffffff, d & 0xffffffff, (kind == 3 and a == 0x7d010004 or kind == 7 and a == 0x7d000000 and mask == 0xff00) and srr0.value or 0, math.floor(m.time:as_double() * 32e6 + 0.5))
    if n == 8192 then f:write(table.concat(buf)); n = 0; buf = {} end
end
machine_subs = {}
local function on(what, sp, a, b, kind, keep)
    machine_subs[#machine_subs + 1] = sp["install_" .. what .. "_tap"](sp, a, b, "mach" .. #machine_subs, function(o, d, mk)
        if not keep or keep(o, d) then put(kind, o, mk, d) end end)
end
-- the kinds; an address keeps its low 24 bits, so 74, 78, 7d and 40 at the top go into the kind
on("write", ppc, 0x74000000, 0x7407ffff, 1); on("write", ppc, 0x78000000, 0x780c0003, 2)
on("write", ppc, 0x7d000000, 0x7d03ffff, 3); on("write", ppc, 0x40000000, 0x4000000f, 4)
on("read", ppc, 0x74000000, 0x7407ffff, 5); on("read", ppc, 0x78000000, 0x7800ffff, 6)
on("read", ppc, 0x7d000000, 0x7d03ffff, 7); on("read", ppc, 0x40000000, 0x4000000f, 8)
local comm = -1
on("read", ppc, 0x780c0000, 0x780c0003, 9, function(o, d) local new = d ~= comm; comm = d; return new end)   -- polls that saw something new
on("write", dsp, 0x400000, 0x41ffff, 10); on("write", dsp, 0x3400000, 0x34000ff, 11)
on("write", snd, 0x300000, 0x30001f, 12); on("write", snd, 0x200000, 0x200fff, 13)
machine_subs[#machine_subs + 1] = emu.add_machine_frame_notifier(function()
    frame = frame + 1
    local p = m.ioport.ports
    put(14, frame, 0, p[":IN0"]:read() << 24 | p[":IN1"]:read() << 16 | p[":IN2"]:read() << 8 | p[":DSW"]:read())
    if frame >= last then f:write(table.concat(buf)); f:close(); print("MACHINE_DONE"); m:exit() end
end)
