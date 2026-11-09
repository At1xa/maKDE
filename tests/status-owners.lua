package.path = 'src/?.lua;' .. package.path
local owners = require('status-owners')
local function check(value, message) if not value then error(message, 2) end end
local text = table.concat({
	"25 Control Center pid=1024 'Status' x=0 y=0 w=1 h=1 alpha=1.00 #1",
	"25 pid=77 'untitled' x=0 y=0 w=1 h=1 alpha=1.00 #2",
	"24 Dock pid=55 'Dock' x=0 y=0 w=1 h=1 alpha=1.00 #3",
	"30 Window Server pid=88 'Window Server' x=0 y=0 w=1 h=1 alpha=1.00 #4",
	"25 Foo Bar Baz pid=9 'Name' x=0 y=0 w=1 h=1 alpha=1.00 #5",
	"25 Control Center pid=1024 'Status' x=0 y=0 w=1 h=1 alpha=1.00 #6",
	"25 Bad pid=nope 'Name' x=0 y=0 w=1 h=1 alpha=1.00 #7",
	" 25 Leading pid=12 'Name' x=0 y=0 w=1 h=1 alpha=1.00 #8",
}, '\n')
local pids = owners.parse(text)
check(#pids == 3 and pids[1] == 9 and pids[2] == 77 and pids[3] == 1024,
	'layer 25 pids are unique and sorted')
check(owners.excluded(nil), 'an exited process is excluded')
check(owners.excluded('/System/Library/PrivateFrameworks/SkyLight.framework/WindowServer'),
	'WindowServer is excluded')
check(owners.excluded('/opt/homebrew/libexec/mak4/build/panel-items'),
	'the panel host is excluded')
check(not owners.excluded('/usr/libexec/ControlCenter'), 'status owners are kept')
check(not owners.excluded('/Applications/Mail.app/Contents/MacOS/Mail'), 'apps are kept')
local seen = {}
for _, pid in ipairs(owners.list('./build/top-windows')) do
	check(not seen[pid], 'live pids are unique')
	seen[pid] = true
	check(not owners.excluded(owners.path(pid)), 'live owners exclude the host and the server')
end
print('PASS: status-owner parsing, filtering and live listing')
local ffi = require('ffi')
ffi.cdef('int getpid(void);')
local self = ffi.C.getpid()
local record, log = os.tmpname(), os.tmpname()
local file = assert(io.open(record, 'w'))
assert(file:write(self, '\n999999\nnot a pid\n', self, '\n  ', self, '  \n'))
file:close()
local live = owners.recorded(record)
check(#live == 1 and live[1] == self, 'recorded owners are unique and running')
check(#owners.recorded(record .. '.missing') == 0, 'a missing record holds no owners')
os.remove(record)
local passed, failed = owners.run({'/bin/sh', '-c', '[ "$3" != 2 ] && echo "$1 $2 $3"', 'owner'},
	'on', {1, 2, 3}, log)
check(#passed == 2 and passed[1] == 1 and passed[2] == 3, 'successful owners are returned')
check(#failed == 1 and failed[1] == 2, 'failed owners are returned')
local _, missing = owners.run({'/nonexistent/mak4-status'}, 'off', {4}, log)
check(#missing == 1 and missing[1] == 4, 'an unlaunchable command fails its owner')
owners.append(record, passed)
file = assert(io.open(log)); local text = file:read('*a'); file:close()
check(text:find('on --pid 1\n', 1, true) and text:find('on --pid 3\n', 1, true)
	and not text:find('--pid 2', 1, true), 'commands append to the log with verb and pid')
file = assert(io.open(record)); text = file:read('*a'); file:close()
check(text == '1\n3\n', 'successful owners are recorded')
os.remove(record); os.remove(log)
print('PASS: status-owner records, concurrent apply/restore and failures')

check(owners.batch({'/bin/false'}, 'on', {}, record, log),
	'an empty batch launches nothing')
check(owners.batch({'/bin/sh', '-c', 'echo "$@"', 'owner'},
	'on', {1, 2, 3}, record, log), 'one command accepts explicit owners')
file = assert(io.open(log)); text = file:read('*a'); file:close()
check(text == 'on --pids 1 2 3\n', 'batch command contains every owner')
check(not owners.batch({'/bin/false'}, 'on', {4, 5}, record, log),
	'a failed batch reports failure')
file = assert(io.open(record)); text = file:read('*a'); file:close()
check(text == '1\n2\n3\n4\n5\n', 'every attempted owner can be restored')
os.remove(record); os.remove(log)
print('PASS: batched adoption, empty lists and partial-failure restoration')
