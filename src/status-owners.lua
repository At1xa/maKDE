local ffi = require('ffi')
ffi.cdef[[
int proc_pidpath(int, void *, unsigned int);
char **environ;
int pipe(int [2]);
int close(int);
int kill(int, int);
int posix_spawn_file_actions_init(void **);
int posix_spawn_file_actions_adddup2(void **, int, int);
int posix_spawn_file_actions_addopen(void **, int, const char *, int, unsigned short);
int posix_spawn_file_actions_destroy(void **);
int posix_spawnattr_init(void **);
int posix_spawnattr_setflags(void **, short);
int posix_spawnattr_destroy(void **);
int posix_spawnp(int *, const char *, void **, void *, char **, char **);
long read(int, void *, unsigned long);
int waitpid(int, int *, int);
]]
local M = {}
local libproc = ffi.load('proc')

-- Status items publish their windows at layer 25; top-windows prints candidate
-- windows one per line with the owning pid.
function M.parse(text)
	local seen, pids = {}, {}
	for line in text:gmatch('[^\n]+') do
		if line:match('^25%s') then
			local pid = tonumber(line:match('%spid=(%d+)'))
			if pid and pid > 0 and not seen[pid] then
				seen[pid] = true
				pids[#pids + 1] = pid
			end
		end
	end
	table.sort(pids)
	return pids
end

-- nil means the process exited or its executable path is unavailable.
function M.path(pid)
	local buffer = ffi.new('char[4096]')
	local length = libproc.proc_pidpath(pid, buffer, 4096)
	if length <= 0 then return nil end
	return ffi.string(buffer, length)
end

function M.excluded(path)
	return path == nil or path:find('WindowServer', 1, true) ~= nil
		or path:sub(-12) == '/panel-items'
end

-- Starts argv with stdin from /dev/null; output goes to the pipe fd or appends to path.
local function spawn(argv, output)
	local actions, attrs, pid = ffi.new('void *[1]'), ffi.new('void *[1]'), ffi.new('int[1]')
	local refs, pointers = {}, ffi.new('char *[?]', #argv + 1)
	for i, value in ipairs(argv) do
		value = tostring(value)
		refs[i] = ffi.new('char[?]', #value + 1, value)
		pointers[i - 1] = refs[i]
	end
	local ok, result = pcall(function()
		assert(ffi.C.posix_spawn_file_actions_init(actions) == 0)
		if type(output) == 'number' then
			assert(ffi.C.posix_spawn_file_actions_adddup2(actions, output, 1) == 0)
		else
			assert(ffi.C.posix_spawn_file_actions_addopen(actions, 1, output, 0x209, 420) == 0)
			assert(ffi.C.posix_spawn_file_actions_adddup2(actions, 1, 2) == 0)
		end
		assert(ffi.C.posix_spawn_file_actions_addopen(actions, 0, '/dev/null', 0, 0) == 0)
		assert(ffi.C.posix_spawnattr_init(attrs) == 0)
		-- Darwin closes every descriptor except those named in the spawn actions.
		assert(ffi.C.posix_spawnattr_setflags(attrs, 0x4000) == 0)
		local code = ffi.C.posix_spawnp(pid, pointers[0], actions, attrs, pointers, ffi.C.environ)
		assert(code == 0, 'Cannot launch ' .. argv[1] .. ' (errno ' .. code .. ')')
		return pid[0]
	end)
	if actions[0] ~= nil then ffi.C.posix_spawn_file_actions_destroy(actions) end
	if attrs[0] ~= nil then ffi.C.posix_spawnattr_destroy(attrs) end
	if not ok then error(result, 0) end
	return result
end

local function wait(pid)
	local status, reaped = ffi.new('int[1]')
	repeat reaped = ffi.C.waitpid(pid, status, 0) until reaped >= 0 or ffi.errno() ~= 4
	assert(reaped == pid, 'Cannot wait for child ' .. pid)
	return status[0]
end

local function capture(tool)
	local pipe = ffi.new('int[2]', {-1, -1})
	local ok, result = pcall(function()
		assert(ffi.C.pipe(pipe) == 0, 'Cannot create status-owner pipe')
		local pid = spawn({tool, '--all'}, pipe[1])
		ffi.C.close(pipe[1]); pipe[1] = -1
		local chunks = {}
		local buffer = ffi.new('char[4096]')
		while true do
			local count = ffi.C.read(pipe[0], buffer, 4096)
			if count == 0 then break end
			if count < 0 then assert(ffi.errno() == 4, 'Cannot read status windows') else
				chunks[#chunks + 1] = ffi.string(buffer, count)
			end
		end
		local status = wait(pid)
		assert(status == 0, tool .. ' could not list status windows (status ' .. status .. ')')
		return table.concat(chunks)
	end)
	for i = 0, 1 do if pipe[i] >= 0 then ffi.C.close(pipe[i]) end end
	if not ok then error(result, 0) end
	return result
end

function M.list(tool)
	local owners = {}
	for _, pid in ipairs(M.parse(capture(tool))) do
		local path = M.path(pid)
		if not M.excluded(path) then owners[#owners + 1] = pid end
	end
	return owners
end

-- Unique recorded owners that still run; a missing record holds none.
function M.recorded(record)
	local file = io.open(record, 'r')
	if not file then return {} end
	local seen, pids = {}, {}
	for line in file:lines() do
		local pid = tonumber(line:match('^%s*(%d+)%s*$'))
		if pid and pid > 0 and not seen[pid] and ffi.C.kill(pid, 0) == 0 then
			seen[pid] = true
			pids[#pids + 1] = pid
		end
	end
	file:close()
	table.sort(pids)
	return pids
end

-- Runs COMMAND VERB --pid PID for every pid at once; returns the pids that
-- succeeded and those that failed, both in pid order.
function M.run(command, verb, pids, log)
	local children = {}
	for _, pid in ipairs(pids) do
		local argv = {}
		for i, value in ipairs(command) do argv[i] = value end
		argv[#argv + 1] = verb; argv[#argv + 1] = '--pid'; argv[#argv + 1] = pid
		local ok, child = pcall(spawn, argv, log)
		children[#children + 1] = {pid = pid, child = ok and child or nil}
	end
	local passed, failed = {}, {}
	for _, entry in ipairs(children) do
		if entry.child and wait(entry.child) == 0 then passed[#passed + 1] = entry.pid
		else failed[#failed + 1] = entry.pid end
	end
	return passed, failed
end

function M.append(record, pids)
	if #pids == 0 then return end
	local file = assert(io.open(record, 'a'))
	for _, pid in ipairs(pids) do assert(file:write(pid, '\n')) end
	assert(file:close())
end
return M
