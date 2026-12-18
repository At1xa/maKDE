if _G._mkd_proc then return _G._mkd_proc end
local ffi = require('ffi')
local bit = require('bit')

ffi.cdef[[
char **environ;
char *getenv(const char *);
int setenv(const char *, const char *, int);
int unsetenv(const char *);
int chdir(const char *);
char *getcwd(char *, size_t);
char *realpath(const char *, char *);
void free(void *);
int access(const char *, int);
int mkdir(const char *, unsigned short);
int rmdir(const char *);
int unlink(const char *);
int chmod(const char *, unsigned short);
int symlink(const char *, const char *);
long readlink(const char *, char *, size_t);
char *mkdtemp(char *);
int open(const char *, int, ...);
int close(int);
int fcntl(int, int, ...);
int pipe(int [2]);
long read(int, void *, unsigned long);
long write(int, const void *, unsigned long);
int posix_spawn_file_actions_init(void **);
int posix_spawn_file_actions_adddup2(void **, int, int);
int posix_spawn_file_actions_addclose(void **, int);
int posix_spawn_file_actions_destroy(void **);
int posix_spawnp(int *, const char *, void **, void *, char **, char **);
int posix_spawn(int *, const char *, void **, void *, char **, char **);
int posix_spawnattr_init(void **);
int posix_spawnattr_setpgroup(void **, int);
int posix_spawnattr_setflags(void **, short);
int posix_spawnattr_setsigdefault(void **, const uint32_t *);
int posix_spawnattr_destroy(void **);
typedef void (*proc_sighandler)(int);
proc_sighandler signal(int, proc_sighandler);
int waitpid(int, int *, int);
int kill(int, int);
int getuid(void);
int getpid(void);
unsigned char *CC_SHA256(const void *, unsigned int, unsigned char *);
struct proc_dirent {
	uint64_t d_ino;
	uint64_t d_seekoff;
	uint16_t d_reclen;
	uint16_t d_namlen;
	uint8_t d_type;
	char d_name[1024];
};
void *opendir(const char *);
struct proc_dirent *readdir(void *);
struct proc_dirent *proc_readdir64(void *) __asm__("_readdir$INODE64");
int closedir(void *);
]]
pcall(ffi.cdef, [[
struct pollfd { int fd; short events; short revents; };
int poll(struct pollfd *, unsigned int, int);
struct timespec { long tv_sec; long tv_nsec; };
int clock_gettime(int, struct timespec *);
]])

local C = ffi.C
local M = {}

C.signal(13, ffi.cast('proc_sighandler', 1))

local readdir_fn = ffi.arch == 'arm64' and C.readdir or C.proc_readdir64

local function cstr_array(values)
	local refs, ptrs = {}, ffi.new('char *[?]', #values + 1)
	for i, s in ipairs(values) do
		s = tostring(s)
		assert(not s:find('\0', 1, true), 'nul byte in argument')
		refs[i] = ffi.new('char[?]', #s + 1, s)
		ptrs[i - 1] = refs[i]
	end
	return ptrs, refs
end

local function build_env(overrides)
	local map, order = {}, {}
	local i = 0
	while C.environ[i] ~= nil do
		local entry = ffi.string(C.environ[i])
		local eq = entry:find('=', 1, true)
		if eq then
			local k = entry:sub(1, eq - 1)
			if map[k] == nil then order[#order + 1] = k end
			map[k] = entry:sub(eq + 1)
		end
		i = i + 1
	end
	if overrides then
		for k, v in pairs(overrides) do
			if v == false then
				map[k] = nil
			else
				if map[k] == nil then order[#order + 1] = k end
				map[k] = tostring(v)
			end
		end
	end
	local out = {}
	for _, k in ipairs(order) do
		if map[k] ~= nil then out[#out + 1] = k .. '=' .. map[k] end
	end
	return out
end

function M.now_ms()
	local ts = ffi.new('struct timespec[1]')
	assert(C.clock_gettime(6, ts) == 0, 'clock_gettime failed')
	return tonumber(ts[0].tv_sec) * 1000.0 + tonumber(ts[0].tv_nsec) / 1e6
end

function M.sleep_ms(ms)
	if ms and ms > 0 then C.poll(nil, 0, math.ceil(ms)) end
end

function M.getuid() return tonumber(C.getuid()) end
function M.getpid() return tonumber(C.getpid()) end

function M.getcwd()
	local p = C.getcwd(nil, 0)
	if p == nil then return nil end
	local s = ffi.string(p)
	C.free(p)
	return s
end

function M.realpath(path)
	local p = C.realpath(path, nil)
	if p == nil then return nil end
	local s = ffi.string(p)
	C.free(p)
	return s
end

function M.dirname(path)
	return path:match('^(.*)/[^/]+$') or '.'
end

function M.exists(path)
	return C.access(path, 0) == 0
end

function M.is_exec(path)
	return C.access(path, 1) == 0
end

function M.is_link(path)
	local buf = ffi.new('char[1]')
	return C.readlink(path, buf, 1) >= 0
end

local function is_dir_follow(path)
	local d = C.opendir(path)
	if d == nil then return false end
	C.closedir(d)
	return true
end

function M.is_dir(path)
	return not M.is_link(path) and is_dir_follow(path)
end

function M.ls(dir)
	local d = C.opendir(dir)
	if d == nil then return nil end
	local out = {}
	while true do
		local ent = readdir_fn(d)
		if ent == nil then break end
		local name = ffi.string(ent.d_name, ent.d_namlen)
		if name ~= '.' and name ~= '..' then
			out[#out + 1] = name
		end
	end
	C.closedir(d)
	table.sort(out)
	return out
end

function M.mkdir_p(path, mode)
	mode = mode or 493
	if path == '' or is_dir_follow(path) then return true end
	local parent = M.dirname(path)
	if parent ~= '' and parent ~= '.' and parent ~= '/' and parent ~= path then
		M.mkdir_p(parent, mode)
	end
	if C.mkdir(path, mode) ~= 0 and not is_dir_follow(path) then
		error('mkdir failed for ' .. path .. ': errno ' .. ffi.errno(), 0)
	end
	return true
end

function M.tmpdir()
	local d = os.getenv('TMPDIR')
	if not d or d == '' then return '/tmp' end
	d = d:gsub('/+$', '')
	return d ~= '' and d or '/'
end

function M.mkdtemp(prefix)
	local tmpl = prefix .. '.XXXXXX'
	local buf = ffi.new('char[?]', #tmpl + 1, tmpl)
	if C.mkdtemp(buf) == nil then
		error('mkdtemp failed for ' .. prefix .. ': errno ' .. ffi.errno(), 0)
	end
	return ffi.string(buf)
end

function M.rm_rf(path)
	if not M.exists(path) and not M.is_link(path) then return true end
	if M.is_link(path) or not M.is_dir(path) then
		return C.unlink(path) == 0
	end
	local entries = M.ls(path) or {}
	for _, name in ipairs(entries) do
		M.rm_rf(path .. '/' .. name)
	end
	return C.rmdir(path) == 0
end

function M.chmod(path, mode)
	assert(C.chmod(path, mode) == 0, 'chmod failed for ' .. path)
end

function M.symlink(target, linkpath)
	assert(C.symlink(target, linkpath) == 0, 'symlink failed for ' .. linkpath)
end

function M.read_file(path)
	local f = assert(io.open(path, 'rb'))
	local s = assert(f:read('*a'))
	assert(f:close())
	return s
end

function M.write_file(path, data)
	local f = assert(io.open(path, 'wb'))
	assert(f:write(data))
	assert(f:close())
end

function M.sha256(data)
	assert(#data <= 0xffffffff, 'hash input exceeds 4 GiB')
	local digest, out = ffi.new('unsigned char[32]'), {}
	assert(C.CC_SHA256(data, #data, digest) ~= nil)
	for i = 0, 31 do out[#out + 1] = string.format('%02x', digest[i]) end
	return table.concat(out)
end

function M.which(name)
	if name:find('/', 1, true) then
		return M.is_exec(name) and name or nil
	end
	local path = os.getenv('PATH') or '/usr/bin:/bin:/usr/sbin:/sbin'
	for dir in path:gmatch('[^:]+') do
		local full = dir .. '/' .. name
		if M.is_exec(full) then return full end
	end
	return nil
end

function M.kill(pid, sig)
	return C.kill(pid, sig or 15) == 0
end

function M.spawn(argv, opts)
	assert(type(argv) == 'table' and #argv >= 1, 'argv must be non-empty')
	opts = opts or {}
	local actions = ffi.new('void *[1]')
	local attrs = ffi.new('void *[1]')
	local pid = ffi.new('int[1]')
	local close_list = {}
	local stdin_w, stdout_r, stderr_r = -1, -1, -1

	assert(C.posix_spawn_file_actions_init(actions) == 0, 'spawn_file_actions_init failed')

	local function track(fd)
		assert(fd >= 0, 'invalid fd: errno ' .. ffi.errno())
		C.fcntl(fd, 2, ffi.new('int', 1))
		close_list[#close_list + 1] = fd
		return fd
	end
	local function mkpipe()
		local fds = ffi.new('int[2]')
		assert(C.pipe(fds) == 0, 'pipe failed')
		return track(fds[0]), track(fds[1])
	end
	local function dup2(fd, target)
		assert(C.posix_spawn_file_actions_adddup2(actions, fd, target) == 0)
	end

	local old_cwd
	local ok, err = pcall(function()
		if opts.stdin ~= nil or opts.pipe_stdin then
			local r
			r, stdin_w = mkpipe()
			dup2(r, 0)
		elseif opts.in_path then
			local r = track(C.open(opts.in_path, 0, ffi.new('int', 0)))
			dup2(r, 0)
		end

		local cap_out = opts.capture_out
		if cap_out == nil then cap_out = opts.capture end
		local cap_err = opts.capture_err
		local out_fd = -1

		if cap_out then
			local w
			stdout_r, w = mkpipe()
			out_fd = w
			dup2(w, 1)
		elseif opts.out_path or opts.out then
			local p = opts.out_path or opts.out
			local fl = bit.bor(1, 0x200, opts.append and 8 or 0x400)
			out_fd = track(C.open(p, fl, ffi.new('int', 420)))
			dup2(out_fd, 1)
		elseif opts.quiet then
			out_fd = track(C.open('/dev/null', 1, ffi.new('int', 0)))
			dup2(out_fd, 1)
		end

		if opts.merge_err and out_fd >= 0 then
			dup2(out_fd, 2)
		elseif cap_err then
			local w
			stderr_r, w = mkpipe()
			dup2(w, 2)
		elseif opts.err_path or opts.err then
			local p = opts.err_path or opts.err
			local fl = bit.bor(1, 0x200, opts.append and 8 or 0x400)
			local efd = (p == (opts.out_path or opts.out) and out_fd >= 0) and out_fd
				or track(C.open(p, fl, ffi.new('int', 420)))
			dup2(efd, 2)
		elseif opts.quiet then
			local nfd = out_fd >= 0 and out_fd or track(C.open('/dev/null', 1, ffi.new('int', 0)))
			dup2(nfd, 2)
		end

		for _, fd in ipairs(close_list) do
			assert(C.posix_spawn_file_actions_addclose(actions, fd) == 0)
		end

		local args, argrefs = cstr_array(argv)
		local envt = build_env(opts.env)
		local envs, envrefs = cstr_array(envt)

		assert(C.posix_spawnattr_init(attrs) == 0)
		assert(C.posix_spawnattr_setsigdefault(attrs, ffi.new('uint32_t[1]', 4096)) == 0)
		local flags = 4
		if opts.pgroup or opts.timeout_ms then
			assert(C.posix_spawnattr_setpgroup(attrs, 0) == 0)
			flags = bit.bor(flags, 2)
		end
		assert(C.posix_spawnattr_setflags(attrs, flags) == 0)

		if opts.cwd then
			old_cwd = M.getcwd()
			assert(C.chdir(opts.cwd) == 0, 'chdir failed: ' .. opts.cwd)
		end

		local rc = C.posix_spawnp(pid, args[0], actions, attrs, args, envs)
		if old_cwd then C.chdir(old_cwd); old_cwd = nil end
		assert(argrefs and envrefs)
		if rc ~= 0 then error('spawn ' .. argv[1] .. ' failed: errno ' .. rc, 0) end
	end)

	if old_cwd then C.chdir(old_cwd) end
	if attrs[0] ~= nil then C.posix_spawnattr_destroy(attrs) end
	C.posix_spawn_file_actions_destroy(actions)

	for _, fd in ipairs(close_list) do
		if not ok or (fd ~= stdin_w and fd ~= stdout_r and fd ~= stderr_r) then
			C.close(fd)
		end
	end
	if not ok then error(err, 0) end

	local ch = {
		pid = pid[0],
		stdin_fd = stdin_w,
		stdout_fd = stdout_r,
		stderr_fd = stderr_r,
		pgroup = (opts.pgroup or opts.timeout_ms) and true or false,
	}

	function ch:wait(timeout_ms)
		if self.raw_status then return self.code, self.sig end
		local st = ffi.new('int[1]')
		local deadline = timeout_ms and (M.now_ms() + timeout_ms)
		while true do
			local r = C.waitpid(self.pid, st, deadline and 1 or 0)
			if r == self.pid then
				self.raw_status = st[0]
				local low = bit.band(st[0], 127)
				if low == 0 then
					self.code = bit.rshift(st[0], 8)
					self.sig = 0
					self.ok = (self.code == 0)
				else
					self.sig = low
					self.code = 128 + low
					self.ok = false
				end
				return self.code, self.sig
			end
			if r < 0 and ffi.errno() ~= 4 then
				error('waitpid failed: errno ' .. ffi.errno(), 0)
			end
			if deadline and M.now_ms() >= deadline then return nil end
			M.sleep_ms(10)
		end
	end

	function ch:terminate(sig)
		C.kill(self.pgroup and -self.pid or self.pid, sig or 15)
	end

	function ch:close()
		if self.stdin_fd >= 0 then C.close(self.stdin_fd); self.stdin_fd = -1 end
		if self.stdout_fd >= 0 then C.close(self.stdout_fd); self.stdout_fd = -1 end
		if self.stderr_fd >= 0 then C.close(self.stderr_fd); self.stderr_fd = -1 end
	end

	return ch
end

function M.run(argv, opts)
	opts = opts or {}
	local ropts = {}
	for k, v in pairs(opts) do ropts[k] = v end
	if ropts.capture_out == nil and ropts.out_path == nil and ropts.out == nil and not ropts.quiet and not ropts.inherit then
		ropts.capture_out = true
	end

	local ch = M.spawn(argv, ropts)
	local stdin_data = opts.stdin
	local stdin_ptr, stdin_len, stdin_off = nil, 0, 0
	if ch.stdin_fd >= 0 then
		if stdin_data ~= nil and #stdin_data > 0 then
			local fl = C.fcntl(ch.stdin_fd, 3, ffi.new('int', 0))
			if fl >= 0 then
				C.fcntl(ch.stdin_fd, 4, ffi.new('int', bit.bor(fl, 4)))
			end
			stdin_ptr = ffi.cast('const char *', stdin_data)
			stdin_len = #stdin_data
		else
			C.close(ch.stdin_fd)
			ch.stdin_fd = -1
		end
	end

	local out_chunks, err_chunks = {}, {}
	local buf = ffi.new('char[32768]')
	local deadline = opts.timeout_ms and (M.now_ms() + opts.timeout_ms)
	local timed_out = false

	while ch.stdin_fd >= 0 or ch.stdout_fd >= 0 or ch.stderr_fd >= 0 do
		local fds, map = {}, {}
		if ch.stdin_fd >= 0 then
			fds[#fds + 1] = { fd = ch.stdin_fd, events = 4, revents = 0 }
			map[#fds] = 'in'
		end
		if ch.stdout_fd >= 0 then
			fds[#fds + 1] = { fd = ch.stdout_fd, events = 1, revents = 0 }
			map[#fds] = 'out'
		end
		if ch.stderr_fd >= 0 then
			fds[#fds + 1] = { fd = ch.stderr_fd, events = 1, revents = 0 }
			map[#fds] = 'err'
		end
		local pfds = ffi.new('struct pollfd[?]', #fds, fds)
		local wait_ms = -1
		if deadline then
			wait_ms = math.max(0, math.ceil(deadline - M.now_ms()))
		end
		local n = C.poll(pfds, #fds, wait_ms)
		if n < 0 then
			if ffi.errno() ~= 4 then break end
		elseif n == 0 and deadline and M.now_ms() >= deadline then
			timed_out = true
			break
		else
			for idx = 1, #fds do
				local rev = pfds[idx - 1].revents
				if rev ~= 0 then
					local fd = pfds[idx - 1].fd
					if map[idx] == 'in' then
						if bit.band(rev, 0x38) ~= 0 then
							C.close(fd)
							ch.stdin_fd = -1
						else
							local chunk = math.min(32768, stdin_len - stdin_off)
							local w = C.write(fd, stdin_ptr + stdin_off, chunk)
							if w > 0 then
								stdin_off = stdin_off + tonumber(w)
								if stdin_off >= stdin_len then
									C.close(fd)
									ch.stdin_fd = -1
								end
							elseif w < 0 then
								local e = ffi.errno()
								if e ~= 4 and e ~= 35 then
									C.close(fd)
									ch.stdin_fd = -1
								end
							end
						end
					else
						local r = C.read(fd, buf, 32768)
						if r > 0 then
							local s = ffi.string(buf, r)
							if map[idx] == 'out' then out_chunks[#out_chunks + 1] = s
							else err_chunks[#err_chunks + 1] = s end
						elseif r == 0 or ffi.errno() ~= 4 then
							C.close(fd)
							if map[idx] == 'out' then ch.stdout_fd = -1
							else ch.stderr_fd = -1 end
						end
					end
				end
			end
		end
	end

	if timed_out then
		ch:terminate(15)
		local c = ch:wait(200)
		if not c then ch:terminate(9); ch:wait() end
		ch:close()
		return {
			ok = false, code = 124, sig = 15, timed_out = true,
			out = table.concat(out_chunks), err = table.concat(err_chunks),
		}
	end

	local code, sig = ch:wait(deadline and math.max(0, deadline - M.now_ms()) or nil)
	if not code then
		ch:terminate(15)
		code, sig = ch:wait(200)
		if not code then ch:terminate(9); code, sig = ch:wait() end
		ch:close()
		return {
			ok = false, code = 124, sig = 15, timed_out = true,
			out = table.concat(out_chunks), err = table.concat(err_chunks),
		}
	end
	ch:close()
	return {
		ok = (code == 0),
		code = code,
		sig = sig,
		out = table.concat(out_chunks),
		err = table.concat(err_chunks),
	}
end

function M.capture(argv, opts)
	local r = M.run(argv, opts)
	return r.out, r.code, r.err
end

_G._mkd_proc = M
return M
