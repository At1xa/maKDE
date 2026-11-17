#!/usr/bin/env luajit
-- Read-only: idle wakeups and a call-stack sample of the running panel-items process.
-- Usage: luajit scripts/panel-wakeup-probe.lua [seconds] [outdir]

local secs = tonumber(arg[1]) or 30
local outdir = arg[2] or "build/probe/panel-wakeups"

local function run(cmd)
	local p = assert(io.popen(cmd .. " 2>&1"))
	local text = p:read("*a")
	p:close()
	return text
end

local function write(name, text)
	local f = assert(io.open(outdir .. "/" .. name, "w"))
	f:write(text)
	f:close()
end

-- Exact process name, so the panel-session --guard wrapper is not matched.
local pid = run("pgrep -x panel-items"):match("%d+")
if not pid then
	io.stderr:write("no panel-items process running\n")
	os.exit(1)
end

os.execute("mkdir -p '" .. outdir .. "'")
write("ps.txt", run("ps -o pid,ppid,%cpu,rss,etime,command -p " .. pid))

-- Idle wakeups per 10 s interval: cost of timers and sources firing while idle.
local samples = math.max(1, math.floor(secs / 10))
write("idle-wakeups.txt", run(string.format(
	"top -l %d -s 10 -stats pid,command,idlew -pid %s", samples + 1, pid)))

-- A short stack sample: which dispatch, timer and AX paths are active.
write("stacks.txt", run(string.format("sample %s %d", pid, secs < 5 and secs or 5)))

local symbols = { "dispatch_after", "NSTimer", "CFRunLoopTimer", "AXObserver",
	"AXUIElement", "NSWorkspace", "usleep", "nanosleep" }
local stacks = run("cat '" .. outdir .. "/stacks.txt'")
local counts = {}
for _, s in ipairs(symbols) do
	local n = 0
	for _ in stacks:gmatch(s) do n = n + 1 end
	counts[#counts + 1] = string.format("%s %d", s, n)
end
write("symbol-counts.txt", table.concat(counts, "\n") .. "\n")

print("pid " .. pid .. ", output in " .. outdir)
