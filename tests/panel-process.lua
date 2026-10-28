local ffi = require('ffi')
package.path = 'src/?.lua;' .. package.path
local process = require('panel-process')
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
]]
local path = os.tmpname()
local child
local inherited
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
	assert(text:find('pid=' .. child .. ' session=' .. child .. ' stdin=-1', 1, true))
	assert(text:find('arg=' .. literal, 1, true) and text:find('inherited=-1', 1, true))
	assert(not pcall(process.spawn, path, log, {helper, fixture, 'ready'}))
	process.stop(path)
	assert(ffi.C.waitpid(child, nil, 0) == child); child = nil
	print('PASS: readiness, detached session, ignored HUP, literal arguments and descriptor isolation')
	for _, mode in ipairs({'exit', 'wrong', 'silent'}) do
		local started, failure = pcall(process.spawn, path, log, {helper, fixture, mode}, 0.1)
		assert(not started and failure:find(mode == 'silent' and 'timed out' or 'before ready', 1, true))
		file = assert(io.open(log)); text = file:read('*a'); file:close()
		local pid = tonumber(text:match('pid=(%d+)'))
		assert(pid and ffi.C.kill(pid, 0) ~= 0 and not process.alive(path))
	end
	assert(not pcall(process.spawn, path, log, {helper, '/nonexistent/mak4-fixture'}))
	assert(not pcall(process.spawn, path, log, {'/nonexistent/mak4-fixture'}))
	print('PASS: early exit, invalid acknowledgement, timeout and exec failures leave no child or PID record')
	os.remove(log)
	local root = '/nonexistent/mak4 legacy'
	local function sleeper(third)
		local pid = ffi.C.fork()
		assert(pid >= 0)
		if pid == 0 then
			local null = ffi.C.open('/dev/null', 2)
			ffi.C.dup2(null, 0); ffi.C.dup2(null, 1)
			local argv = ffi.new('char *[4]', {ffi.cast('char *', root .. '/build/panel-items'),
				ffi.cast('char *', 'preview'), ffi.cast('char *', third)})
			ffi.C.execv(fixture, argv)
			ffi.C._exit(127)
		end
		for _ = 1, 100 do
			local argv = process.argv(pid)
			if argv and argv[1] == root .. '/build/panel-items' then break end
			ffi.C.usleep(10000)
		end
		return pid
	end
	local legacy, other = sleeper(root), sleeper(root .. '-other')
	local found = process.legacy(root)
	assert(#found == 1 and found[1] == legacy)
	local status = ffi.new('int[1]')
	assert(ffi.C.waitpid(legacy, status, 0) == legacy and status[0] == 15)
	assert(ffi.C.kill(other, 0) == 0)
	ffi.C.kill(other, 9); ffi.C.waitpid(other, nil, 0)
	print('PASS: legacy preview stop matches executable, verb and root exactly')
end
local ok, err = pcall(test)
if child and child > 0 then ffi.C.kill(child, 9); ffi.C.waitpid(child, nil, 0) end
if inherited then ffi.C.close(inherited) end
os.remove(path)
os.remove(path .. '.log')
assert(ok, err)
