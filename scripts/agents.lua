#!/usr/bin/env luajit
-- Keeps Codex and Claude working on mak4 while nobody is watching, one at a time:
-- they share this checkout and the live desktop.
--
--   scripts/agents.lua start       work in the background until stopped
--   scripts/agents.lua run         the same, in this terminal (Ctrl-C stops it)
--   scripts/agents.lua stop        stop after the current turn
--   scripts/agents.lua stop now    stop now, ending the current turn
--   scripts/agents.lua status      what is running, and the latest log lines
--
-- Each turn gives one agent its goal below. The first agent in `order` whose
-- usage is available takes the next turn; when none is, the loop sleeps until
-- the earliest reset. A snapshot (scripts/backup.sh) is taken before each turn
-- and every half hour during it. Logs are in research/local/agents/.

-- Settings. Edit these.
local settings = {
  order = { "codex", "claude" }, -- who goes first when both can run
  turnHours = 3,                 -- a turn is ended after this long
  snapshotMinutes = 30,
  idleTurns = 2,                 -- turns in a row without a commit before resting
  idleHours = 5,                 -- how long an agent rests after that
  codexModel = os.getenv("CODEX_MODEL") or "gpt-6.1-sol",
  claudeModel = os.getenv("CLAUDE_MODEL") or "claude-opus-5-5",
}

local rules = [[
Follow AGENTS.md exactly. Work only on the goal above. Other agents commit to
this branch between your turns: build on their work and do not revert it unless
it is broken. Never push. Never touch ~/Backups. Never run brew or Python. Do
not start native menu-bar retirement work (PANEL_CHECKLIST.md RETIREMENT ORDER):
it patches system processes and needs the user. If the goal cannot advance
without the user, write down what is needed in PANEL_CHECKLIST.md, commit that
and stop.]]

local goals = {
  codex = [[
Continue mak4 unattended. Your goal is lower running cost. Read AGENTS.md,
README.md and research/NOTES.md. Measure first: `mak4 -v on`, `mak4 -v status`,
`mak4 -v off` then `mak4 on` again, and the idle CPU and RSS of mak4's processes
and of the owners its runtimes load into. Targets are startup time, shutdown
time, idle memory and idle CPU. Take the largest measured cost you can reduce
without changing behaviour, make one focused change, validate it as AGENTS.md
requires, run make install and commit with the before and after numbers in the
message. Then take the next cost, until your usage runs out.]],
  claude = [[
Continue mak4 unattended. Your goal is fewer dependencies and less code. Read
AGENTS.md, README.md, research/CANDIDATES.md and the PERL AND PYTHON REPLACEMENT
section of PANEL_CHECKLIST.md. Take the first unchecked replacement, or the next
candidate whose disposition calls for replacement or removal. Prove the new
code gives the same results as the old (byte-identical output where it can),
validate it as AGENTS.md requires, run make install and commit with what you
measured. Update the checklist and CANDIDATES.md to the current state. Then take
the next one, until your usage runs out.]],
}

local ffi = require("ffi")
local bit = require("bit")
ffi.cdef[[
int fork(void);
int setsid(void);
int setpgid(int, int);
int getpid(void);
int execvp(const char *, const char **);
int open(const char *, int, ...);
int dup2(int, int);
int chdir(const char *);
void _exit(int);
int waitpid(int, int *, int);
int kill(int, int);
int poll(void *, unsigned long, int);
int sigprocmask(int, const uint32_t *, uint32_t *);
int sigpending(uint32_t *);
int unsetenv(const char *);
char *realpath(const char *, char *);
void free(void *);
long write(int, const void *, unsigned long);
]]
local C = ffi.C
local O_WRONLY, O_APPEND, O_CREAT, O_RDONLY = 0x1, 0x8, 0x200, 0x0
local WNOHANG, SIGHUP, SIGINT, SIGKILL, SIGTERM = 1, 1, 2, 9, 15
local SIG_BLOCK, SIG_SETMASK = 1, 3

local function absolute(path)
  local p = C.realpath(path, nil)
  if p == nil then return nil end
  local s = ffi.string(p)
  C.free(p)
  return s
end

local ROOT = absolute((arg[0]:match("^(.*)/") or ".") .. "/..")
local LOGS = ROOT .. "/research/local/agents"
local PIDFILE, STOPFILE, LOOPLOG = LOGS .. "/pid", LOGS .. "/stop", LOGS .. "/loop.log"

local function exists(path) local f = io.open(path) if f then f:close() end return f ~= nil end
local function slurp(path) local f = io.open(path) if not f then return "" end local s = f:read("a") f:close() return s end
local function write(path, s) local f = assert(io.open(path, "w")) f:write(s) f:close() end
local function sleepms(ms) C.poll(nil, 0, ms) end
local function stamp(t) return os.date("%m-%d %H:%M", t) end
local function say(s)
  local line = stamp() .. " " .. s .. "\n"
  io.write(line) io.flush()
  local f = io.open(LOOPLOG, "a") if f then f:write(line) f:close() end
end
local function alive(pid) return pid and C.kill(pid, 0) == 0 end
local function head() local p = assert(io.popen("git -C '" .. ROOT .. "' rev-parse HEAD 2>/dev/null")) local s = p:read("l") p:close() return s end

-- SIGINT, SIGTERM and SIGHUP stay blocked and are polled, so a turn's process
-- group is always ended before the loop exits.
local blocked = bit.bor(bit.lshift(1, SIGHUP - 1), bit.lshift(1, SIGINT - 1), bit.lshift(1, SIGTERM - 1))
local function interrupted()
  local set = ffi.new("uint32_t[1]")
  C.sigpending(set)
  return bit.band(set[0], blocked) ~= 0
end

-- Runs argv in its own process group with output appended to log. Returns the
-- exit status, or nil, reason when it was ended. every(seconds) runs alongside.
local function cstring(s) return ffi.new("char[?]", #s + 1, s) end
-- The current child's argument strings. Everything the child uses exists before
-- fork and stays reachable from here: the collector must not free it before exec.
local arguments
local function run(argv, log, limit, every)
  local cargv = ffi.new("const char *[?]", #argv + 1)
  arguments = {}
  for i, s in ipairs(argv) do arguments[i] = cstring(s) cargv[i - 1] = arguments[i] end
  local clog, croot, cnull = cstring(log), cstring(ROOT), cstring("/dev/null")
  local empty, mode = ffi.new("uint32_t[1]", 0), ffi.new("int", 420)
  local failed = cstring("agents.lua: cannot run " .. argv[1] .. "\n")
  local pid = C.fork()
  if pid == 0 then
    C.setpgid(0, 0)
    C.sigprocmask(SIG_SETMASK, empty, nil)
    C.chdir(croot)
    local null, out = C.open(cnull, O_RDONLY), C.open(clog, bit.bor(O_WRONLY, O_APPEND, O_CREAT), mode)
    C.dup2(null, 0) C.dup2(out, 1) C.dup2(out, 2)
    C.execvp(cargv[0], cargv)
    C.write(2, failed, ffi.sizeof(failed) - 1)
    C._exit(127)
  end
  if pid < 0 then return nil, "fork failed" end
  C.setpgid(pid, pid)
  local status, start, last, reason = ffi.new("int[1]"), os.time(), os.time(), nil
  while C.waitpid(pid, status, WNOHANG) == 0 do
    if interrupted() then reason = "interrupted"
    elseif limit and os.time() - start >= limit then reason = "time limit" end
    if reason then
      C.kill(-pid, SIGTERM)
      for _ = 1, 100 do if C.waitpid(pid, status, WNOHANG) ~= 0 then break end sleepms(100) end
      C.kill(-pid, SIGKILL)
      C.waitpid(pid, status, 0)
      return nil, reason
    end
    if every and os.time() - last >= every.seconds then last = os.time() every.run() end
    sleepms(1000)
  end
  local s = status[0]
  if bit.band(s, 0x7f) == 0 then return bit.band(bit.rshift(s, 8), 0xff) end
  return 128 + bit.band(s, 0x7f)
end

local function snapshot()
  if exists(ROOT .. "/scripts/backup.sh") and run({ ROOT .. "/scripts/backup.sh" }, "/dev/null") ~= 0 then
    say("snapshot failed")
  end
end

-- Usage limits: the time each agent can run again, or nil when the log shows none.
local function codexReset(log)
  if not log:find("hit your usage limit", 1, true) then return nil end
  local h, m, ampm
  for a, b, c in log:gmatch("try again at (%d+):(%d+) ([AP]M)") do h, m, ampm = tonumber(a), tonumber(b), c end
  if not h then return os.time() + 1800 end
  h = h % 12 + (ampm == "PM" and 12 or 0)
  local t = os.date("*t")
  t.hour, t.min, t.sec = h, m, 0
  local when = os.time(t)
  if when <= os.time() then when = when + 86400 end
  return when + 60
end
local function claudeReset(log)
  local when
  for w in log:gmatch('"status":"rejected","resetsAt":(%d+)') do when = tonumber(w) end
  if when then return when + 60 end
  if log:find('"is_error":true', 1, true) and log:lower():find("limit", 1, true) then return os.time() + 1800 end
  return nil
end

local agents = {
  codex = {
    argv = function() return { "codex", "exec", "--json", "-m", settings.codexModel, "-c", "model_reasoning_effort=low",
      "--dangerously-bypass-approvals-and-sandbox", goals.codex .. "\n\n" .. rules } end,
    reset = codexReset,
  },
  claude = {
    argv = function() return { "claude", "-p", goals.claude .. "\n\n" .. rules, "--model", settings.claudeModel,
      "--dangerously-skip-permissions", "--output-format", "stream-json", "--verbose" } end,
    reset = claudeReset,
  },
}

-- One turn. Returns true when the agent committed.
local function turn(name, agent)
  local log = LOGS .. "/" .. os.date("%Y-%m-%d-%H%M%S") .. "-" .. name .. ".log"
  snapshot()
  local before = head()
  say(name .. " started (" .. log .. ")")
  local rc, reason = run(agent.argv(), log, settings.turnHours * 3600,
    { seconds = settings.snapshotMinutes * 60, run = snapshot })
  local after = head() or "gone"
  local ended = rc and ("exit " .. rc) or reason
  if before == after or not before then
    say(name .. " finished, " .. ended .. ", no commit")
  else
    say(name .. " finished, " .. ended .. ":")
    local p = assert(io.popen("git -C '" .. ROOT .. "' log --oneline " .. before .. ".." .. after))
    for line in p:lines() do say("  " .. line) end
    p:close()
  end
  return before ~= after, slurp(log), reason
end

local function loop()
  os.execute("mkdir -p '" .. LOGS .. "'")
  os.remove(STOPFILE)
  write(PIDFILE, C.getpid() .. "\n")
  C.sigprocmask(SIG_BLOCK, ffi.new("uint32_t[1]", blocked), nil)
  -- Variables a mak4 command exported to the shell that started this would change
  -- how the agents' mak4 and test runs behave.
  local env = assert(io.popen("env"))
  for line in env:lines() do
    local name = line:match("^(MAK4_[%w_]+)=")
    if name then C.unsetenv(name) end
  end
  env:close()
  -- Keep the Mac awake while this runs.
  run({ "/bin/sh", "-c", "exec /usr/bin/caffeinate -i -w " .. C.getpid() .. " &" }, "/dev/null")
  local ready, idle = {}, {}
  for _, name in ipairs(settings.order) do ready[name], idle[name] = 0, 0 end
  say("started; " .. table.concat(settings.order, " then "))
  while not exists(STOPFILE) and exists(ROOT .. "/.git") and not interrupted() do
    local name
    for _, n in ipairs(settings.order) do if os.time() >= ready[n] then name = n break end end
    if name then
      local committed, log, reason = turn(name, agents[name])
      local reset = agents[name].reset(log)
      if reason == "interrupted" then break end
      if reset then ready[name] = reset say(name .. " usage resets " .. stamp(reset)) end
      if committed then idle[name] = 0
      elseif not reset then
        idle[name] = idle[name] + 1
        if idle[name] >= settings.idleTurns then
          idle[name], ready[name] = 0, os.time() + settings.idleHours * 3600
          say(name .. " made no commits; resting until " .. stamp(ready[name]))
        end
      end
    else
      local wake = math.huge
      for _, n in ipairs(settings.order) do wake = math.min(wake, ready[n]) end
      say("waiting until " .. stamp(wake))
      while os.time() < wake and not exists(STOPFILE) and not interrupted() do sleepms(1000) end
    end
  end
  os.remove(PIDFILE)
  say("stopped")
end

local function running()
  local pid = tonumber(slurp(PIDFILE):match("%d+"))
  if alive(pid) then return pid end
end

local function usage()
  io.stderr:write("usage: agents.lua start | run | stop [now] | status\n")
  os.exit(2)
end

local command = arg[1]
if command == "run" or command == "start" then
  if running() then io.stderr:write("agents are already running (pid " .. running() .. ")\n") os.exit(1) end
  os.execute("mkdir -p '" .. LOGS .. "'")
  if command == "start" then
    local pid = C.fork()
    if pid ~= 0 then
      print("agents started; log " .. LOOPLOG .. "\nscripts/agents.lua status shows progress, stop ends it.")
      os.exit(0)
    end
    C.setsid()
    local null, out = C.open("/dev/null", O_RDONLY), C.open(LOOPLOG, bit.bor(O_WRONLY, O_APPEND, O_CREAT), ffi.new("int", 420))
    C.dup2(null, 0) C.dup2(null, 1) C.dup2(out, 2)
  end
  loop()
elseif command == "stop" and (arg[2] == nil or arg[2] == "now") then
  local pid = running()
  if not pid then print("agents are not running") os.exit(0) end
  write(STOPFILE, "")
  if arg[2] == "now" then C.kill(pid, SIGTERM) print("stopping now")
  else print("stopping after the current turn") end
elseif command == "status" then
  local pid = running()
  print(pid and ("running (pid " .. pid .. ")") or "not running")
  local lines = {}
  for line in slurp(LOOPLOG):gmatch("[^\n]+") do lines[#lines + 1] = line end
  for i = math.max(1, #lines - 9), #lines do print(lines[i]) end
else
  usage()
end
