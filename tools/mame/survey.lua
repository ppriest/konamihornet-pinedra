-- PPC load a frame over a long run: load.csv has the PC samples in work and in the frame wait, and a picture every CORE_SNAP frames
local OUT, ENDF, SNAP, m = os.getenv("CORE_OUT"), tonumber(os.getenv("CORE_FRAME")), tonumber(os.getenv("CORE_SNAP") or "1500"), manager.machine
local WAIT = { {0x802024D4,0x8020253F},{0x80205F74,0x80205F97},{0x80209414,0x80209417},{0x80213340,0x80213457},{0x80213734,0x802137DF},{0x802136BC,0x802136FF},{0x8021303C,0x8021304F},{0x8020964C,0x802096C7} }
local st, work, wait, n, memo = m.devices[":maincpu"].state["CURPC"], 0, 0, 0, {}
local csv = io.open(OUT .. "/load.csv", "w"); csv:write("frame,work,wait\n")
survey_co = coroutine.wrap(function() while true do
    emu.wait(1 / 6000)
    local pc = st.value
    if memo[pc] == nil then memo[pc] = false; for _, r in ipairs(WAIT) do if pc >= r[1] and pc <= r[2] then memo[pc] = true end end end
    if memo[pc] then wait = wait + 1 else work = work + 1 end
end end)
survey_sub = emu.add_machine_frame_notifier(function()
    n = n + 1; csv:write(n, ",", work, ",", wait, "\n"); work, wait = 0, 0
    if n % SNAP == 0 then m.video:snapshot(); csv:flush() end
    if n >= ENDF then csv:close(); print("SURVEY_OK"); m:exit() end
end)
survey_co()
