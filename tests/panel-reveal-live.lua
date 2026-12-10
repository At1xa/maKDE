package.path = 'tests/?.lua;' .. package.path
local proc = require('proc')
local record = (os.getenv('TMPDIR') or '/tmp/') .. 'mak4/panel/menus.pid'
local file = assert(io.open(record), 'Installed Global Menu watcher is not running')
local watcher = assert(tonumber(file:read('*l'):match('^(%d+) ')))
file:close()
assert(proc.alive(watcher), 'Installed Global Menu watcher is not running')
local path = assert(proc.path(watcher), 'Menu owner executable unavailable')
if path:match('/panel%-session$') then
    local supervisor = assert(proc.info(watcher))
    assert(supervisor.uid == proc.uid, 'Menu supervisor ownership changed')
    local found
    for _, pid in ipairs(proc.children(watcher)) do
        local info, executable = proc.info(pid), proc.path(pid)
        if info and info.ppid == watcher and info.uid == proc.uid and
            executable == path:gsub('/panel%-session$', '/menubar-bar') then
            assert(not found, 'Multiple Global Menu watcher children')
            found = pid
        end
    end
    watcher = assert(found, 'Global Menu watcher child is unavailable')
end
local identity = assert(proc.info(watcher))
assert(identity.uid == proc.uid and proc.path(watcher):match('/menubar%-bar$'),
    'Global Menu watcher identity changed')
local stopped = identity.status == 4
-- Pause discovery only; the installed host and existing owner runtimes keep running.
if not stopped then assert(proc.signal(watcher, 17), 'Cannot pause menu discovery') end
local ok, result = xpcall(function()
    local root = assert(proc.path(watcher):match('^(.*)/build/menubar%-bar$'))
    local command = {'./build/panel-reveal-live-test', root}
    assert(#arg <= 2,
        'usage: panel-reveal-live.lua [HOLD_SECONDS] [--new-space]')
    for _, value in ipairs(arg) do command[#command + 1] = value end
    return proc.run(command)
end, debug.traceback)
local current = proc.info(watcher)
if not stopped and current and current.start_sec == identity.start_sec and
    current.start_usec == identity.start_usec then
    assert(proc.signal(watcher, 19), 'Cannot resume menu discovery')
end
assert(ok, result)
os.exit(result)
