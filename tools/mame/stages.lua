-- A long run's reference (tools/stages.py): frames.bin has four words a frame, the inputs (IN0, IN1, IN2, DSW), the scenes
-- handed over, the Voodoo swaps asked for, and the time in 32 MHz clocks' low word; stage.bin a byte a frame, the game's stage. A picture every CORE_SNAP frames.
local OUT, ENDF, SNAP, m = os.getenv("CORE_OUT"), tonumber(os.getenv("CORE_FRAME")), tonumber(os.getenv("CORE_SNAP") or "1500"), manager.machine
local ppc, dsp = m.devices[":maincpu"].spaces["program"], m.devices[":dsp1"].spaces["data"]
local f, n, flips, swaps, bank = assert(io.open(OUT .. "/frames.bin", "wb")), 0, 0, 0, 0
local g = assert(io.open(OUT .. "/stage.bin", "wb"))
stages_subs = {
    ppc:install_write_tap(0x780c0000, 0x780c0003, "flips", function(o, d, mask)
        if mask >> 24 ~= 0 and d & 0x1000000 ~= bank then bank = bank ~ 0x1000000; flips = flips + 1 end end),
    dsp:install_write_tap(0x240004a, 0x240004a, "swaps", function() swaps = swaps + 1 end),
    dsp:install_write_tap(0x248004a, 0x248004a, "swaps2", function() swaps = swaps + 1 end),
    emu.add_machine_frame_notifier(function()
        n = n + 1; local p = m.ioport.ports
        f:write(string.pack("<I4I4I4I4", p[":IN0"]:read() << 24 | p[":IN1"]:read() << 16 | p[":IN2"]:read() << 8 | p[":DSW"]:read(), flips, swaps, math.floor(m.time:as_double() * 32e6 + 0.5) & 0xffffffff))
        g:write(string.char(ppc:read_u8(0x80004936)))
        if n % SNAP == 0 then
            m.video:snapshot(); f:flush(); g:flush()
        end
        if n >= ENDF then f:close(); g:close(); print("STAGES_OK"); m:exit() end
    end) }
