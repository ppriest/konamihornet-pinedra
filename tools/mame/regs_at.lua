-- The Voodoo's registers as they stand at each triangle or fill of frame CORE_AT, each different set once with its count: CORE_OUT/regs.txt
local m = manager.machine; local ds, n, r, seen, order = m.devices[":dsp1"].spaces["data"], 0, {}, {}, {}
local at, f = tonumber(os.getenv("CORE_AT")), io.open(os.getenv("CORE_OUT") .. "/regs.txt", "w")
local show = { 0x41, 0x42, 0x43, 0x44, 0x45, 0x4b, 0x4c, 0x51, 0x52, 0xc0, 0xc1, 0x58, 0x60, 0x6f, 0x70, 0x77 }
regs_sub = ds:install_write_tap(0x2400000, 0x24fffff, "regs", function(o, d)
    local k = (o - 0x2400000) & 0xff
    if (k == 0x20 or k == 0x40 or k == 0x49) and n == at then
        local s = { string.format("cmd%02x", k) }; for _, i in ipairs(show) do s[#s + 1] = string.format("%02x=%x", i, r[i] or 0) end
        s = table.concat(s, " "); if not seen[s] then order[#order + 1] = s; seen[s] = 0 end; seen[s] = seen[s] + 1
        if seen[s] == 1 then local w = {}; for _, i in ipairs({ 0x02, 0x03, 0x0b, 0x0c, 0x0f, 0x22, 0x23, 0x2b, 0x2c, 0x2f, 0x37, 0x3f, 0x08, 0x28 }) do w[#w + 1] = string.format("%02x=%x", i, r[i] or 0) end; order[#order] = s; seen[s .. "#"] = table.concat(w, " ") end
    end
    r[k] = d
end)
regs_end = emu.add_machine_frame_notifier(function() n = n + 1; if n > at then for _, s in ipairs(order) do f:write(seen[s], " ", s, "\n    first: ", seen[s .. "#"], "\n") end; f:close(); print("REGS_DONE"); m:exit() end end)
