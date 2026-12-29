-- The fog table and colour the SHARC gives the Voodoo, each time they differ: CORE_OUT/fog.txt
local m = manager.machine; local ds, f, n, t = m.devices[":dsp1"].spaces["data"], io.open(os.getenv("CORE_OUT") .. "/fog.txt", "w"), 0, {}
fog_sub = ds:install_write_tap(0x2400000, 0x24fffff, "fog", function(o, d)
    local r = (o - 0x2400000) & 0xff
    if (r >= 0x58 and r <= 0x77 or r == 0x4b or r == 0x42) and t[r] ~= d then t[r] = d; f:write(string.format("%d %02x %08x\n", n, r, d)); f:flush() end end)
fog_end = emu.add_machine_frame_notifier(function() n = n + 1; if n >= tonumber(os.getenv("CORE_TO")) then print("FOG_DONE"); m:exit() end end)
