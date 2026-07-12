local ffi = require('ffi')
ffi.cdef[[
struct proc_bsdinfo {
 uint32_t flags, status, xstatus, pid, ppid;
 uint32_t uid, gid, ruid, rgid, svuid, svgid, reserved;
 char comm[16], name[32];
 uint32_t nfiles, pgid, jobc, tdev, tpgid;
 int32_t nice;
 uint64_t start_sec, start_usec;
};
int proc_pidinfo(int, int, uint64_t, void *, int);
int kill(int, int);
int usleep(unsigned int);
unsigned int getuid(void);
char **environ;
int pipe(int [2]);
int close(int);
int fcntl(int, int, ...);
long read(int, void *, unsigned long);
int waitpid(int, int *, int);
int posix_spawn_file_actions_init(void **);
int posix_spawn_file_actions_adddup2(void **, int, int);
int posix_spawn_file_actions_addopen(void **, int, const char *, int, unsigned short);
int posix_spawn_file_actions_destroy(void **);
int posix_spawnattr_init(void **);
int posix_spawnattr_setflags(void **, short);
int posix_spawnattr_destroy(void **);
int posix_spawnp(int *, const char *, void **, void *, char **, char **);
struct pollfd { int fd; short events, revents; };
int poll(struct pollfd *, unsigned int, int);
struct timespec { long sec, nsec; };
int clock_gettime(int, struct timespec *);
]]
local M = {}
local proc = ffi.load('proc')
local function identity(pid)
	pid = tonumber(pid)
	if not pid or pid < 1 or pid > 2147483647 or pid % 1 ~= 0 then return nil end
	local info = ffi.new('struct proc_bsdinfo')
	if proc.proc_pidinfo(pid, 3, 0, info, ffi.sizeof(info)) ~= ffi.sizeof(info) then
		local err = ffi.errno()
		if err == 3 then return nil end -- ESRCH: the process has exited.
		error('Cannot inspect panel process ' .. pid .. ' (errno ' .. err .. ')')
	end
	if info.status == 5 or info.uid ~= ffi.C.getuid() then return nil end
	return os.date('%a %b %e %H:%M:%S %Y', tonumber(info.start_sec)):gsub(' +', ' ')
end
local function record(path)
	local file, _, err = io.open(path, 'r')
	if not file then
		if err == 2 then return nil end
		error('Cannot read panel record: ' .. path)
	end
	local line = file:read('*a')
	file:close()
	local pid, start = line:match('^(%d+) ([^\n]+)\n?$')
	return tonumber(pid), start
end
function M.alive(path)
	local pid, start = record(path)
	return pid ~= nil and identity(pid) == start
end
function M.write(path, pid)
	local start = assert(identity(pid), 'Panel process is not running')
	local file = assert(io.open(path, 'w'))
	assert(file:write(pid .. ' ' .. start .. '\n'))
	assert(file:close())
end
local function vector(values)
	local refs, pointers = {}, ffi.new('char *[?]', #values + 1)
	for i, value in ipairs(values) do
		assert(type(value) == 'string' and not value:find('\0', 1, true),
			'Invalid process argument')
		refs[i] = ffi.new('char[?]', #value + 1, value)
		pointers[i - 1] = refs[i]
	end
	return pointers, refs
end
local function now()
	local time = ffi.new('struct timespec')
	assert(ffi.C.clock_gettime(6, time) == 0, 'Cannot read monotonic clock')
	return tonumber(time.sec) + tonumber(time.nsec) / 1e9
end
function M.spawn(path, log, argv, timeout)
	timeout = timeout or 10
	assert(timeout > 0 and timeout < math.huge, 'Invalid startup timeout')
	assert(#argv > 0 and not M.alive(path), 'Panel process is already running')
	local actions, attrs = ffi.new('void *[1]'), ffi.new('void *[1]')
	local pipe, pid = ffi.new('int[2]', {-1, -1}), ffi.new('int[1]')
	local ok, result = pcall(function()
		assert(ffi.C.pipe(pipe) == 0, 'Cannot create readiness pipe')
		for i = 0, 1 do assert(ffi.C.fcntl(pipe[i], 2, ffi.new('int', 1)) == 0) end
		assert(ffi.C.posix_spawn_file_actions_init(actions) == 0)
		assert(ffi.C.posix_spawn_file_actions_adddup2(actions, pipe[1], 3) == 0)
		assert(ffi.C.posix_spawn_file_actions_addopen(actions, 0, '/dev/null', 0, 0) == 0)
		assert(ffi.C.posix_spawn_file_actions_addopen(actions, 1, log, 0x601, 384) == 0)
		assert(ffi.C.posix_spawn_file_actions_adddup2(actions, 1, 2) == 0)
		assert(ffi.C.posix_spawnattr_init(attrs) == 0)
		-- Darwin closes every descriptor except those named in spawn actions.
		assert(ffi.C.posix_spawnattr_setflags(attrs, 0x4000) == 0)
		local environment, index = {'MAK4_PANEL_READY_FD=3'}, 0
		while ffi.C.environ[index] ~= nil do
			local value = ffi.string(ffi.C.environ[index])
			if not value:match('^MAK4_PANEL_READY_FD=') then environment[#environment + 1] = value end
			index = index + 1
		end
		local args, argrefs = vector(argv)
		local env, envrefs = vector(environment)
		local code = ffi.C.posix_spawnp(pid, args[0], actions, attrs, args, env)
		assert(argrefs and envrefs)
		assert(code == 0, 'Cannot launch panel process (errno ' .. code .. ')')
		ffi.C.close(pipe[1]); pipe[1] = -1
		local deadline = now() + timeout
		local event = ffi.new('struct pollfd[1]', {{pipe[0], 1, 0}})
		while true do
			local left = deadline - now()
			assert(left > 0, 'Panel startup timed out; see ' .. log)
			local count = ffi.C.poll(event, 1, math.min(2147483647, math.ceil(left * 1000)))
			if count > 0 then break end
			assert(count == 0 or ffi.errno() == 4, 'Cannot wait for panel readiness')
		end
		local byte, count = ffi.new('char[1]')
		repeat count = ffi.C.read(pipe[0], byte, 1) until count >= 0 or ffi.errno() ~= 4
		assert(count == 1 and byte[0] == 82, 'Panel exited before ready; see ' .. log)
		M.write(path, pid[0])
		return tonumber(pid[0])
	end)
	if actions[0] ~= nil then ffi.C.posix_spawn_file_actions_destroy(actions) end
	if attrs[0] ~= nil then ffi.C.posix_spawnattr_destroy(attrs) end
	for i = 0, 1 do if pipe[i] >= 0 then ffi.C.close(pipe[i]) end end
	if not ok then
		if pid[0] > 0 then
			local status, reaped = ffi.new('int[1]')
			repeat reaped = ffi.C.waitpid(pid[0], status, 1) until reaped >= 0 or ffi.errno() ~= 4
			if reaped == 0 then
				assert(ffi.C.kill(pid[0], 9) == 0 or ffi.errno() == 3,
					result .. '; cannot terminate failed panel child ' .. pid[0])
				repeat reaped = ffi.C.waitpid(pid[0], status, 0) until reaped >= 0 or ffi.errno() ~= 4
			end
		end
		error(result, 0)
	end
	return result
end
function M.stop(path)
	local pid, start = record(path)
	local function alive() return pid ~= nil and identity(pid) == start end
	for _, signal in ipairs({15, 9}) do
		if not alive() then break end
		assert(ffi.C.kill(pid, signal) == 0 or ffi.errno() == 3,
			'Cannot signal panel process ' .. pid)
		for _ = 1, 100 do
			if not alive() then break end
			ffi.C.usleep(10000)
		end
	end
	assert(not alive(), 'Panel process did not stop; retaining its PID record')
	local ok, _, err = os.remove(path)
	assert(ok or err == 2, 'Cannot remove panel record: ' .. path)
end
return M
