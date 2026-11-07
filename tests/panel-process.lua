local ffi = require('ffi')
package.path = 'src/?.lua;' .. package.path
local process = require('panel-process')
local proc = require('proc')
ffi.cdef[[
int getpid(void);
int fork(void);
int pipe(int [2]);
long read(int, void *, unsigned long);
long write(int, const void *, unsigned long);
int close(int);
int pause(void);
int waitpid(int, int *, int);
void _exit(int);
typedef void (*panel_signal)(int);
panel_signal signal(int, panel_signal);
int open(const char *, int, ...);
int execv(const char *, char *const *);
int dup2(int, int);
int access(const char *, int);
]]
local path = os.tmpname()
local child
local inherited
local listener
local function put(text)
	local file = assert(io.open(path, 'w'))
	assert(file:write(text))
	assert(file:close())
end
local function test()
	process.write(path, ffi.C.getpid())
	assert(process.alive(path))
	local file = assert(io.open(path))
	local saved = file:read('*a'); file:close()
	put(saved:gsub(' (%a)', '  %1', 1))
	assert(not process.alive(path))
	put('0 invalid\n'); assert(not process.alive(path))
	put('malformed\n'); process.stop(path)
	assert(not process.alive(path))
	print('PASS: own identity, malformed records and absent files')
	local pipe = ffi.new('int[2]')
	assert(ffi.C.pipe(pipe) == 0)
	child = ffi.C.fork()
	assert(child >= 0)
	if child == 0 then
		ffi.C.close(pipe[0])
		ffi.C.signal(15, ffi.cast('panel_signal', 1))
		ffi.C.write(pipe[1], 'x', 1)
		while true do ffi.C.pause() end
	end
	ffi.C.close(pipe[1])
	assert(ffi.C.read(pipe[0], ffi.new('char[1]'), 1) == 1)
	ffi.C.close(pipe[0])
	process.write(path, child)
	assert(process.alive(path))
	put(child .. ' wrong start time\n')
	process.stop(path)
	assert(ffi.C.kill(child, 0) == 0)
	print('PASS: mismatched birth time does not signal the process')
	process.write(path, child)
	assert(not pcall(process.stop, path, 0.02))
	assert(process.alive(path) and ffi.C.kill(child, 0) == 0)
	print('PASS: drain timeout preserves the live child and its ownership record')
	process.stop(path)
	local status = ffi.new('int[1]')
	assert(ffi.C.waitpid(child, status, 0) == child)
	child = nil
	assert(status[0] == 9 and not process.alive(path))
	print('PASS: TERM-resistant owned child killed before record removal')
	local log = path .. '.log'
	local helper, fixture = './build/panel-session', './build/panel-process-fixture'
	local literal = 'spaces "quotes" $() ; `literal`'
	local file = assert(io.open(path, 'w')); file:close()
	local fd = ffi.C.open(path, 0)
	assert(fd >= 0)
	inherited = ffi.C.fcntl(fd, 0, ffi.new('int', 64))
	ffi.C.close(fd)
	assert(inherited >= 64)
	os.remove(path)
	child = process.spawn(path, log, {helper, '/usr/bin/env', 'MAK4_PROCESS_TEST=1',
		fixture, 'delayed', literal, tostring(inherited)})
	assert(process.alive(path))
	assert(ffi.C.kill(child, 1) == 0)
	ffi.C.usleep(10000)
	assert(process.alive(path))
	file = assert(io.open(log)); local text = file:read('*a'); file:close()
	-- The supervisor leads the session; the host runs in it as its child.
	assert(text:find(' session=' .. child .. ' stdin=-1', 1, true))
	assert(text:find('arg=' .. literal, 1, true) and text:find('inherited=-1', 1, true))
	assert(not pcall(process.spawn, path, log, {helper, fixture, 'ready'}))
	process.stop(path)
	assert(ffi.C.waitpid(child, nil, 0) == child); child = nil
	print('PASS: readiness, detached session, ignored HUP, literal arguments and descriptor isolation')
	local serving = ffi.new('int[2]')
	assert(ffi.C.pipe(serving) == 0)
	local gate = path .. '.gate'
	listener = ffi.C.fork()
	assert(listener >= 0)
	if listener == 0 then
		ffi.C.close(serving[1])
		local byte = ffi.new('char[1]')
		if ffi.C.read(serving[0], byte, 1) ~= 1 or byte[0] ~= 83 or
		    ffi.C.access(path, 0) == 0 then ffi.C._exit(1) end
		local fd = ffi.C.open(gate, 0x201, ffi.new('int', 384))
		if fd < 0 then ffi.C._exit(1) end
		ffi.C.close(fd)
		ffi.C._exit(0)
	end
	child = process.spawn(path, log, {helper, fixture, 'serving', gate}, 1, serving[1])
	ffi.C.close(serving[0])
	local status = ffi.new('int[1]')
	assert(ffi.C.waitpid(listener, status, 0) == listener and status[0] == 0)
	listener = nil
	assert(process.alive(path))
	process.stop(path)
	assert(ffi.C.waitpid(child, nil, 0) == child); child = nil
	os.remove(gate)
	print('PASS: transport acknowledgement permits setup before final readiness and PID publication')
	for _, mode in ipairs({'exit', 'wrong', 'silent', 'serving-exit', 'serving-duplicate', 'serving-silent'}) do
		assert(ffi.C.pipe(serving) == 0)
		local started, failure = pcall(process.spawn, path, log, {helper, fixture, mode}, 0.1, serving[1])
		assert(not started and failure:find(mode:find('silent', 1, true) and 'timed out' or 'before ready', 1, true))
		local byte = ffi.new('char[1]')
		local count = ffi.C.read(serving[0], byte, 1)
		assert(mode:match('^serving') and count == 1 and byte[0] == 83 or
		    not mode:match('^serving') and count == 0)
		assert(ffi.C.read(serving[0], byte, 1) == 0)
		ffi.C.close(serving[0])
		file = assert(io.open(log)); text = file:read('*a'); file:close()
		local pid = tonumber(text:match('pid=(%d+)'))
		local info = pid and proc.info(pid)
		assert(pid and ffi.C.kill(pid, 0) ~= 0 and not process.alive(path),
		    ('%s: pid=%s status=%s parent=%s log=%q'):format(mode, tostring(pid),
		    info and tostring(info.status) or 'gone',
		    info and tostring(info.ppid) or 'gone', text))
	end
	local started, failure = pcall(process.spawn, path, log,
	    {fixture, 'wrong-stubborn'}, 0.1)
	assert(not started and failure:find('before ready', 1, true))
	file = assert(io.open(log)); text = file:read('*a'); file:close()
	local stubborn = assert(tonumber(text:match('pid=(%d+)')))
	assert(ffi.C.kill(stubborn, 0) ~= 0 and not process.alive(path))
	assert(not pcall(process.spawn, path, log, {helper, '/nonexistent/mak4-fixture'}))
	assert(not pcall(process.spawn, path, log, {'/nonexistent/mak4-fixture'}))
	print('PASS: early exit, invalid acknowledgement, timeout and exec failures leave no child or PID record')
	os.remove(log)

end
local ok, err = pcall(test)
if child and child > 0 then ffi.C.kill(child, 9); ffi.C.waitpid(child, nil, 0) end
if listener and listener > 0 then ffi.C.kill(listener, 9); ffi.C.waitpid(listener, nil, 0) end
if inherited then ffi.C.close(inherited) end
os.remove(path)
os.remove(path .. '.log')
os.remove(path .. '.gate')
assert(ok, err)
