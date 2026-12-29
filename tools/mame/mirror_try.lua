-- Thrill Drive's mirror with one register value changed while its clip rectangle is set. CORE_TRY "reg:from:to,..." hex; a picture at the end
local m = manager.machine; local ds, n, on, try = m.devices[":dsp1"].spaces["data"], 0, false, {}
for r, a, b in (os.getenv("CORE_TRY") or ""):gmatch("(%x+):(%x+):(%x+)") do try[#try + 1] = { tonumber(r, 16), tonumber(a, 16), tonumber(b, 16) } end
try_sub = ds:install_write_tap(0x2400000, 0x24fffff, "try", function(o, d)
    local r = (o - 0x2400000) & 0xff
    if r == 0x46 then on = d == 0x800180 end
    if on then for _, t in ipairs(try) do if r == t[1] and d == t[2] then return t[3] end end end
end)
try_end = emu.add_machine_frame_notifier(function() n = n + 1; if n == 3604 then m.video:snapshot() end; if n >= tonumber(os.getenv("CORE_TO")) then print("TRY_DONE"); m:exit() end end)
