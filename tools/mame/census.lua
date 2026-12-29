-- A script of the Hornet core's (CORE_INNER, a census that exits at frame CORE_TO) with a picture every CORE_SNAP frames.
local n, snap = 0, tonumber(os.getenv("CORE_SNAP") or "500")
census_sub = emu.add_machine_frame_notifier(function() n = n + 1; if n % snap == 0 then manager.machine.video:snapshot() end end)
local inner = os.getenv("CORE_INNER") or ""
if inner ~= "" then dofile(inner)
else
    local held, pressed = {}, {}
    for f, port, mask, len in (os.getenv("CORE_EVENTS") or ""):gmatch("(%d+):(%w+):(%x+):(%d+)") do pressed[#pressed + 1] = { tonumber(f), ":" .. port, tonumber(mask, 16), tonumber(len) } end
    plain_sub = emu.add_machine_frame_notifier(function()
        for _, p in ipairs(pressed) do
            if n == p[1] then manager.machine.ioport.ports[p[2]]:field(p[3]):set_value(1) elseif n == p[1] + p[4] then manager.machine.ioport.ports[p[2]]:field(p[3]):set_value(0) end
        end
        if n >= tonumber(os.getenv("CORE_TO")) then print("PLAIN_DONE"); manager.machine:exit() end
    end)
end
