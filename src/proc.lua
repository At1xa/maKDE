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
int proc_pidpath(int, void *, unsigned int);
int proc_listallpids(void *, int);
int proc_listchildpids(int, void *, int);
unsigned int getuid(void);
int getpid(void);
int kill(int, int);
int usleep(unsigned int);
char **environ;
int pipe(int [2]);
int close(int);
long read(int, void *, unsigned long);
int waitpid(int, int *, int);
int posix_spawn_file_actions_init(void **);
int posix_spawn_file_actions_adddup2(void **, int, int);
int posix_spawn_file_actions_addopen(void **, int, const char *, int, unsigned short);
int posix_spawn_file_actions_addinherit_np(void **, int);
int posix_spawn_file_actions_destroy(void **);
int posix_spawnattr_init(void **);
int posix_spawnattr_setflags(void **, short);
int posix_spawnattr_destroy(void **);
int posix_spawnp(int *, const char *, void **, void *, char **, char **);
struct mak4_kevent { uintptr_t ident; int16_t filter; uint16_t flags; uint32_t fflags; intptr_t data; void *udata; };
int kqueue(void);
int kevent(int, const struct mak4_kevent *, int, struct mak4_kevent *, int, const long *);
]]
local M = {}
local libproc = ffi.load('proc')
local uid = ffi.C.getuid()
M.uid, M.self, M.lib = uid, ffi.C.getpid(), libproc

function M.info(pid)
	local info = ffi.new('struct proc_bsdinfo')
	if libproc.proc_pidinfo(pid, 3, 0, info, ffi.sizeof(info)) ~= ffi.sizeof(info) then return nil end
	return info
end

-- nil means the process exited or its executable path is unavailable.
function M.path(pid)
	local buffer = ffi.new('char[4096]')
	local length = libproc.proc_pidpath(pid, buffer, 4096)
	if length <= 0 then return nil end
	return ffi.string(buffer, length)
end

function M.alive(pid)
	return ffi.C.kill(pid, 0) == 0
end

function M.signal(pid, signal)
	return ffi.C.kill(pid, signal) == 0
end

function M.pids()
	local count = libproc.proc_listallpids(nil, 0)
	assert(count > 0, 'Cannot list processes')
	local buffer = ffi.new('int[?]', count + 64)
	count = libproc.proc_listallpids(buffer, ffi.sizeof(buffer))
	assert(count > 0, 'Cannot list processes')
	local pids = {}
	for i = 0, count - 1 do if buffer[i] > 0 then pids[#pids + 1] = buffer[i] end end
	table.sort(pids)
	return pids
end

function M.children(pid)
	local buffer = ffi.new('int[256]')
	local count = libproc.proc_listchildpids(pid, buffer, ffi.sizeof(buffer))
	local pids = {}
	for i = 0, count - 1 do if buffer[i] > 0 then pids[#pids + 1] = buffer[i] end end
	return pids
end

-- The lowest pid of this user's processes named NAME, like pgrep -u UID -x NAME.
-- The 32-byte name holds what the 16-byte comm truncates.
function M.find(name)
	for _, pid in ipairs(M.pids()) do
		local info = M.info(pid)
		if info and info.uid == uid and info.status ~= 5 then
			local full = ffi.string(info.name)
			if full == '' then full = ffi.string(info.comm) end
			if full == name then return pid end
		end
	end
	return nil
end

local function vector(values)
	local refs, pointers = {}, ffi.new('char *[?]', #values + 1)
	for i, value in ipairs(values) do
		value = tostring(value)
		assert(not value:find('\0', 1, true), 'Invalid process argument')
		refs[i] = ffi.new('char[?]', #value + 1, value)
		pointers[i - 1] = refs[i]
	end
	return pointers, refs
end

-- Each stream is nil (inherited), a descriptor, a path opened for appending,
-- or 'stdout' for stderr to follow stdout. stdin defaults to /dev/null.
local function stream(actions, fd, how)
	if how == nil then
		assert(ffi.C.posix_spawn_file_actions_addinherit_np(actions, fd) == 0)
	elseif how == 'stdout' then
		assert(ffi.C.posix_spawn_file_actions_adddup2(actions, 1, fd) == 0)
	elseif type(how) == 'number' then
		assert(ffi.C.posix_spawn_file_actions_adddup2(actions, how, fd) == 0)
	else
		local flags = fd == 0 and 0 or 0x209
		assert(ffi.C.posix_spawn_file_actions_addopen(actions, fd, how, flags, 420) == 0)
	end
end

function M.spawn(argv, io)
	io = io or {}
	local actions, attrs, pid = ffi.new('void *[1]'), ffi.new('void *[1]'), ffi.new('int[1]')
	local args, refs = vector(argv)
	local ok, result = pcall(function()
		assert(ffi.C.posix_spawn_file_actions_init(actions) == 0)
		stream(actions, 0, io.stdin or '/dev/null')
		stream(actions, 1, io.stdout)
		stream(actions, 2, io.stderr)
		assert(ffi.C.posix_spawnattr_init(attrs) == 0)
		-- Darwin closes every descriptor except those named in the spawn actions.
		assert(ffi.C.posix_spawnattr_setflags(attrs, 0x4000) == 0)
		local code = ffi.C.posix_spawnp(pid, args[0], actions, attrs, args, ffi.C.environ)
		assert(refs)
		assert(code == 0, 'Cannot launch ' .. argv[1] .. ' (errno ' .. code .. ')')
		return pid[0]
	end)
	if actions[0] ~= nil then ffi.C.posix_spawn_file_actions_destroy(actions) end
	if attrs[0] ~= nil then ffi.C.posix_spawnattr_destroy(attrs) end
	if not ok then error(result, 0) end
	return result
end

-- The exit code, or 128 plus the signal, like the shell's $?.
function M.wait(pid, nohang)
	local status, reaped = ffi.new('int[1]')
	repeat reaped = ffi.C.waitpid(pid, status, nohang and 1 or 0) until reaped >= 0 or ffi.errno() ~= 4
	if nohang and reaped == 0 then return nil end
	assert(reaped == pid, 'Cannot wait for child ' .. pid)
	local signal = bit.band(status[0], 0x7f)
	if signal ~= 0 then return 128 + signal end
	return bit.band(bit.rshift(status[0], 8), 0xff)
end

function M.run(argv, io)
	local ok, pid = pcall(M.spawn, argv, io)
	if not ok then return 127 end
	return M.wait(pid)
end

function M.capture(argv, io)
	io = io or {}
	local pipe = ffi.new('int[2]', {-1, -1})
	local ok, status, text = pcall(function()
		assert(ffi.C.pipe(pipe) == 0, 'Cannot create pipe')
		local pid = M.spawn(argv, {stdin = io.stdin, stdout = pipe[1], stderr = io.stderr})
		ffi.C.close(pipe[1]); pipe[1] = -1
		local chunks, buffer = {}, ffi.new('char[4096]')
		while true do
			local count = ffi.C.read(pipe[0], buffer, 4096)
			if count == 0 then break end
			if count < 0 then assert(ffi.errno() == 4, 'Cannot read ' .. argv[1]) else
				chunks[#chunks + 1] = ffi.string(buffer, count)
			end
		end
		return M.wait(pid), table.concat(chunks)
	end)
	for i = 0, 1 do if pipe[i] >= 0 then ffi.C.close(pipe[i]) end end
	if not ok then error(status, 0) end
	return status, text
end

-- Waits up to SECONDS for PID to exit (EVFILT_PROC NOTE_EXIT), without reaping it.
-- True once it has exited, false on timeout.
function M.exited(pid, seconds)
	local queue = ffi.C.kqueue()
	assert(queue >= 0, 'Cannot create kqueue')
	local change, event = ffi.new('struct mak4_kevent'), ffi.new('struct mak4_kevent')
	change.ident, change.filter, change.flags, change.fflags = pid, -5, 0x11, 0x80000000
	local limit = ffi.new('long[2]', math.floor(seconds), math.floor(seconds % 1 * 1e9))
	local count
	if ffi.C.kevent(queue, change, 1, nil, 0, nil) < 0 then
		count = ffi.errno() == 3 and 1 or -1 -- ESRCH: already gone
	else
		repeat count = ffi.C.kevent(queue, nil, 0, event, 1, limit) until count >= 0 or ffi.errno() ~= 4
	end
	ffi.C.close(queue)
	assert(count >= 0, 'Cannot wait for ' .. pid)
	return count > 0
end

function M.sleep(seconds)
	ffi.C.usleep(math.floor(seconds * 1e6))
end
return M
