package.path = 'src/?.lua;' .. package.path
local runtime, proc = require('runtime'), require('proc')
local function check(value, message) if not value then error(message, 2) end end
local function put(path, text) local f = assert(io.open(path, 'w')); f:write(text); f:close() end
local function exists(path) local f = io.open(path); if f then f:close() end; return f ~= nil end
local state = os.tmpname()
os.remove(state)
runtime.setup('/nonexistent/mak4', state)
check(runtime.app('finder-preview') == 'Finder' and runtime.app('dock-tile') == 'Dock'
	and runtime.app('menubar-icons-cc') == 'ControlCenter'
	and runtime.app('menubar-icons-input') == 'TextInputMenuAgent', 'runtimes map to their apps')
check(runtime.dylib('menubar-icons-input') == '/nonexistent/mak4/build/menubar-icons.dylib'
	and runtime.dylib('dock-tile') == '/nonexistent/mak4/build/dock-tile.dylib', 'runtimes map to libraries')
runtime.tidy()
-- exited times out on a live child, sees its exit, accepts an unreaped zombie,
-- and leaves the status for wait.
do
	local child = proc.spawn({'/bin/sleep', '0.2'})
	check(not proc.exited(child, 0.01), 'exited times out on a running child')
	check(proc.exited(child, 5), 'exited sees the child exit')
	check(proc.exited(child, 0.01), 'exited accepts an unreaped zombie')
	check(proc.wait(child) == 0, 'exited leaves the status for wait')
end
-- Pings answer only on the "live" port; releases are logged.
local tool, calls = state .. '/call', state .. '/calls'
put(tool, '#!/bin/sh\necho "$1 $2" >>' .. calls .. '\n[ "$1" = org.mak4.dock-tile-live ]\n')
os.execute('chmod +x ' .. tool)
runtime.call_tool = tool
local dock = proc.spawn({"/bin/sleep", "30"})
local find, path = proc.find, proc.path
proc.find = function(name) return name == "Dock" and dock or find(name) end
proc.path = function(pid)
	return pid == dock and "/System/Library/CoreServices/Dock.app/Contents/MacOS/Dock" or path(pid)
end
put(state .. '/dock-tile.loaded', dock .. ' org.mak4.dock-tile-live\n')
put(state .. '/dock-background.loaded', dock .. ' org.mak4.dock-background-gone\n')
put(state .. '/finder-preview.loaded', 'bad org.mak4.finder-preview-old\n')
put(state .. '/dock-services.loaded', proc.self .. ' org.mak4.dock-services-old\n')
put(state .. '/menubar-icons-cc.loaded', dock .. ' org.mak4.other-name\n')
put(state .. '/removed.loaded', dock .. ' org.mak4.removed-old\n')
for _, file in ipairs({'dock-tile-live', 'dock-tile-old', 'dock-background-gone'}) do
	put(state .. '/' .. file .. '.dylib', '')
end
runtime.tidy()
check(exists(state .. '/dock-tile.loaded') and exists(state .. '/dock-tile-live.dylib'),
	'an answering runtime keeps its record and library')
for _, name in ipairs({'dock-background', 'finder-preview', 'dock-services', 'menubar-icons-cc', 'removed'}) do
	check(not exists(state .. '/' .. name .. '.loaded'), name .. ' record is removed')
end
check(not exists(state .. '/dock-tile-old.dylib') and not exists(state .. '/dock-background-gone.dylib'),
	'unrecorded libraries are removed')
local f = assert(io.open(calls)); local log = f:read('*a'); f:close()
check(log:find('org.mak4.removed-old release', 1, true), 'a removed runtime is released')
check(not log:find('dock-services', 1, true) and not log:find('finder-preview', 1, true),
	'records of other processes and malformed records are not contacted')
check(runtime.loaded('dock-tile', dock) == 'org.mak4.dock-tile-live', 'the recorded port is returned')
check(runtime.loaded('dock-tile', dock + 1) == nil, 'another pid has no port')
local null = assert(io.open('/dev/null', 'w'))
local stdout = io.output()
io.output(null)
local restore, verify = runtime.run('dock-background', false, {'restore'}), runtime.run('dock-background', false, {'verify'})
io.output(stdout)
check(restore == 0 and verify == 1, 'an app without the runtime passes restore and fails verify')
proc.find, proc.path = find, path
check(proc.signal(dock, 15), "stop owned identity fixture")
proc.wait(dock)
os.execute('rm -rf ' .. state)
print('PASS: runtime mapping, state tidying, records and unloaded runs')
