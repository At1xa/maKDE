package.path = 'src/?.lua;' .. package.path
local proc = require('proc')
local process = require('panel-process')
local record = (os.getenv('TMPDIR') or '/tmp/') .. 'mak4/panel/menus.pid'
assert(process.alive(record), 'Installed Global Menu watcher is not running')
local file = assert(io.open(record))
local watcher = assert(tonumber(file:read('*l'):match('^(%d+) ')))
file:close()
local identity = assert(proc.info(watcher))
assert(identity.uid == proc.uid and proc.path(watcher):match('/menubar%-bar$'),
    'Global Menu watcher identity changed')
local stopped = identity.status == 4
-- Pause discovery only; the installed host and existing owner runtimes keep running.
if not stopped then assert(proc.signal(watcher, 17), 'Cannot pause menu discovery') end
local ok, result = xpcall(function()
    local result = proc.run({'./build/panel-reveal-live-test'})
    if result ~= 0 then return result end
    local root = assert(proc.path(watcher):match('^(.*)/build/menubar%-bar$'))
    return proc.run({'./build/panel-reveal-live-test', '--runtime', root})
end, debug.traceback)
local current = proc.info(watcher)
if not stopped and current and current.start_sec == identity.start_sec and
    current.start_usec == identity.start_usec then
    assert(proc.signal(watcher, 19), 'Cannot resume menu discovery')
end
assert(ok, result)
os.exit(result)
