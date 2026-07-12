local ffi = require("ffi")
local bit = require("bit")
ffi.cdef[[
char **environ;
char *realpath(const char *, char *);
char *getcwd(char *, size_t);
void free(void *);
int setenv(const char *, const char *, int);
int chdir(const char *);
int mkdir(const char *, unsigned short);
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
int posix_spawnattr_init(void **);
int posix_spawnattr_setpgroup(void **, int);
int posix_spawnattr_setflags(void **, short);
int posix_spawnattr_setsigdefault(void **, const uint32_t *);
int posix_spawnattr_destroy(void **);
typedef void (*research_signal_handler)(int);
research_signal_handler signal(int, research_signal_handler);
int execvp(const char *, char **);
int waitpid(int, int *, int);
int kill(int, int);
struct pollfd { int fd; short events; short revents; };
int poll(struct pollfd *, unsigned int, int);
struct timespec { long tv_sec; long tv_nsec; };
int clock_gettime(int, struct timespec *);
unsigned char *CC_SHA256(const void *, unsigned int, unsigned char *);
]]
local C = ffi.C
C.signal(13, ffi.cast('research_signal_handler', 1))
local M = {}
local array = { __json = "array" }
M.null = setmetatable({}, { __json = "null" })
function M.array(t) return setmetatable(t or {}, array) end

function M.decode(s)
	local p, depth = 1, 0
	local function fail() error("invalid JSON at byte " .. p, 0) end
	local function ws() local _, e = s:find("^[ \t\r\n]*", p); p = (e or p - 1) + 1 end
	local function utf8(n)
		if n < 128 then return string.char(n) end
		if n < 2048 then return string.char(192 + math.floor(n / 64), 128 + n % 64) end
		if n < 65536 then return string.char(224 + math.floor(n / 4096), 128 + math.floor(n / 64) % 64, 128 + n % 64) end
		return string.char(240 + math.floor(n / 262144), 128 + math.floor(n / 4096) % 64, 128 + math.floor(n / 64) % 64, 128 + n % 64)
	end
	local escapes = { ['"'] = '"', ['\\'] = '\\', ['/'] = '/', b = '\b', f = '\f', n = '\n', r = '\r', t = '\t' }
	local function hex()
		local h = s:sub(p, p + 3)
		if #h ~= 4 or h:find("[^%x]") then fail() end
		p = p + 4
		return tonumber(h, 16)
	end
	local function str()
		p = p + 1
		local out = {}
		while p <= #s do
			local c = s:sub(p, p); p = p + 1
			if c == '"' then return table.concat(out) end
			if c == '\\' then
				c = s:sub(p, p); p = p + 1
				if c == 'u' then
					local n = hex()
					if n >= 0xd800 and n <= 0xdbff then
						if s:sub(p, p + 1) ~= '\\u' then fail() end
						p = p + 2
						local low = hex()
						if low < 0xdc00 or low > 0xdfff then fail() end
						n = 0x10000 + (n - 0xd800) * 1024 + low - 0xdc00
					elseif n >= 0xdc00 and n <= 0xdfff then fail() end
					out[#out + 1] = utf8(n)
				elseif escapes[c] then out[#out + 1] = escapes[c]
				else fail() end
			elseif c:byte() < 32 then fail()
			else out[#out + 1] = c end
		end
		fail()
	end
	local value
	value = function()
		ws(); depth = depth + 1
		if depth > 128 then fail() end
		local c, v = s:sub(p, p)
		if c == '"' then v = str()
		elseif c == '[' or c == '{' then
			local isarray, last = c == '[', c == '[' and ']' or '}'
			v = isarray and M.array() or {}; p = p + 1; ws()
			if s:sub(p, p) ~= last then
				while true do
					local key = #v + 1
					if not isarray then
						if s:sub(p, p) ~= '"' then fail() end
						key = str(); ws()
						if s:sub(p, p) ~= ':' then fail() end
						p = p + 1
					end
					v[key] = value(); ws()
					if s:sub(p, p) == last then break end
					if s:sub(p, p) ~= ',' then fail() end
					p = p + 1; ws()
				end
			end
			p = p + 1
		elseif s:sub(p, p + 3) == 'null' then v = M.null; p = p + 4
		elseif s:sub(p, p + 3) == 'true' then v = true; p = p + 4
		elseif s:sub(p, p + 4) == 'false' then v = false; p = p + 5
		else
			local start = p
			if c == '-' then p = p + 1 end
			if s:sub(p, p) == '0' then p = p + 1
			else
				local n = s:match('^[1-9]%d*', p); if not n then fail() end
				p = p + #n
			end
			if s:sub(p, p) == '.' then
				p = p + 1; local n = s:match('^%d+', p); if not n then fail() end; p = p + #n
			end
			if s:sub(p, p):match('[eE]') and p <= #s then
				p = p + 1; if s:sub(p, p):match('[+-]') then p = p + 1 end
				local n = s:match('^%d+', p); if not n then fail() end; p = p + #n
			end
			v = tonumber(s:sub(start, p - 1)); if not v or v == math.huge or v == -math.huge then fail() end
		end
		depth = depth - 1
		return v
	end
	local v = value(); ws(); if p <= #s then fail() end
	return v
end

function M.encode(v)
	local function quote(s)
		return '"' .. s:gsub('[%z\1-\31\\"]', function(c)
			if c == '"' or c == '\\' then return '\\' .. c end
			return string.format('\\u%04x', c:byte())
		end) .. '"'
	end
	local function encode(x, depth)
		assert(depth < 128, "JSON nesting too deep")
		if x == M.null then return 'null' end
		local t = type(x)
		if t == 'string' then return quote(x) end
		if t == 'boolean' then return tostring(x) end
		if t == 'number' then
			assert(x == x and math.abs(x) ~= math.huge, "non-finite JSON number")
			return string.format('%.17g', x)
		end
		assert(t == 'table', "invalid JSON value")
		local out, keys = {}, {}
		if getmetatable(x) == array or #x > 0 then
			for _, item in ipairs(x) do out[#out + 1] = encode(item, depth + 1) end
			return '[' .. table.concat(out, ',') .. ']'
		end
		for key in pairs(x) do assert(type(key) == 'string', "invalid JSON object key"); keys[#keys + 1] = key end
		table.sort(keys)
		for _, key in ipairs(keys) do out[#out + 1] = quote(key) .. ':' .. encode(x[key], depth + 1) end
		return '{' .. table.concat(out, ',') .. '}'
	end
	return encode(v, 0)
end

function M.read(path)
	local f = assert(io.open(path, 'rb')); local s = assert(f:read('*a')); assert(f:close()); return s
end
function M.write(path, data)
	local f = assert(io.open(path, 'wb')); assert(f:write(data)); assert(f:close())
end
function M.exists(path) local f = io.open(path, 'rb'); if f then f:close(); return true end; return false end
function M.dirname(path) return path:match('^(.*)/[^/]+$') or '.' end
function M.absolute(path)
	local p = C.realpath(path, nil)
	if p ~= nil then local s = ffi.string(p); C.free(p); return s end
	if path:sub(1, 1) ~= '/' then
		local cwd = assert(C.getcwd(nil, 0)); path = ffi.string(cwd) .. '/' .. path; C.free(cwd)
	end
	local parts = {}
	for part in path:gmatch('[^/]+') do
		if part == '..' then table.remove(parts) elseif part ~= '.' then parts[#parts + 1] = part end
	end
	return '/' .. table.concat(parts, '/')
end
M.root = M.absolute(M.dirname(debug.getinfo(1, 'S').source:sub(2)) .. '/../..')
M.localdir = M.root .. '/research/local'
function M.setenv(key, value) assert(C.setenv(key, value, 1) == 0, 'cannot set ' .. key) end
function M.defaultenv(key, value) if not os.getenv(key) then M.setenv(key, value) end end
function M.now() local t = ffi.new('struct timespec[1]'); assert(C.clock_gettime(6, t) == 0); return tonumber(t[0].tv_sec) + tonumber(t[0].tv_nsec) / 1e9 end
function M.sleep(ms) C.poll(nil, 0, ms) end
local function vector(values)
	local refs, ptrs = {}, ffi.new('char *[?]', #values + 1)
	for i, s in ipairs(values) do
		assert(type(s) == 'string' and not s:find('\0', 1, true), 'invalid process argument')
		refs[i] = ffi.new('char[?]', #s + 1, s); ptrs[i - 1] = refs[i]
	end
	return ptrs, refs
end

function M.spawn(argv, opts)
	opts = opts or {}
	local actions, pid = ffi.new('void *[1]'), ffi.new('int[1]')
	assert(C.posix_spawn_file_actions_init(actions) == 0, 'cannot initialize spawn actions')
	local descriptors = {}
	local function track(fd) assert(fd >= 0, 'cannot open process descriptor'); C.fcntl(fd, 2, ffi.new('int', 1)); descriptors[#descriptors + 1] = fd; return fd end
	local function pipe()
		local fds = ffi.new('int[2]'); assert(C.pipe(fds) == 0, 'cannot create pipe')
		return track(fds[0]), track(fds[1])
	end
	local function dup(fd, target) assert(C.posix_spawn_file_actions_adddup2(actions, fd, target) == 0) end
	local input, output, childin, childout, attrs
	local group = opts.group or opts.timeout
	local ok, result = pcall(function()
	if opts.pipe or opts.input then childin, input = pipe(); dup(childin, 0) end
	if opts.pipe or opts.capture then output, childout = pipe(); dup(childout, 1)
	elseif opts.out then childout = track(C.open(opts.out, bit.bor(1, 0x200, opts.append and 8 or 0x400), ffi.new('int', 420))); dup(childout, 1) end
	if opts.err then
		local fd = opts.err == opts.out and childout or track(C.open(opts.err, bit.bor(1, 0x200, opts.append and 8 or 0x400), ffi.new('int', 420)))
		dup(fd, 2)
	end
	for _, fd in ipairs(descriptors) do assert(C.posix_spawn_file_actions_addclose(actions, fd) == 0) end
	local environment = {}
	local i = 0
	while C.environ[i] ~= nil do environment[#environment + 1] = ffi.string(C.environ[i]); i = i + 1 end
	local args, argrefs = vector(argv)
	local env, envrefs = vector(environment)
	attrs = ffi.new('void *[1]'); assert(C.posix_spawnattr_init(attrs) == 0)
	local defaults = ffi.new('uint32_t[1]', 4096)
	assert(C.posix_spawnattr_setsigdefault(attrs, defaults) == 0)
	if group then assert(C.posix_spawnattr_setpgroup(attrs, 0) == 0) end
	assert(C.posix_spawnattr_setflags(attrs, group and 6 or 4) == 0)
	local code = C.posix_spawnp(pid, args[0], actions, attrs, args, env)
	assert(argrefs and envrefs)
	return code
	end)
	if attrs and attrs[0] ~= nil then C.posix_spawnattr_destroy(attrs) end
	C.posix_spawn_file_actions_destroy(actions)
	for _, fd in ipairs(descriptors) do if not ok or result ~= 0 or (fd ~= input and fd ~= output) then C.close(fd) end end
	if not ok then error(result, 0) end
	assert(result == 0, 'cannot execute ' .. argv[1] .. ': errno ' .. result)
	local child = { pid = pid[0], input = input, output = output, buffered = '' }
	function child:terminate(signal) C.kill(group and -self.pid or self.pid, signal or 15) end
	function child:closeInput() if self.input then C.close(self.input); self.input = nil end end
	function child:write(s)
		local at = 0
		while at < #s do
			local n = C.write(assert(self.input), s:sub(at + 1), #s - at)
			if n < 0 and ffi.errno() ~= 4 then error('child input closed', 0) end
			if n > 0 then at = at + tonumber(n) end
		end
	end
	function child:read(timeout)
		if not self.output then return nil end
		local fd = ffi.new('struct pollfd[1]', {{self.output, 1, 0}})
		local n = C.poll(fd, 1, timeout and math.max(0, math.ceil(timeout * 1000)) or -1)
		assert(n > 0, n == 0 and 'child response timed out' or 'child poll failed')
		local buf = ffi.new('char[32768]'); n = C.read(self.output, buf, 32768)
		assert(n >= 0, 'child read failed')
		if n == 0 then C.close(self.output); self.output = nil; return nil end
		return ffi.string(buf, n)
	end
	function child:line(timeout)
		local deadline = timeout and M.now() + timeout
		while true do
			local at = self.buffered:find('\n', 1, true)
			if at then local line = self.buffered:sub(1, at - 1); self.buffered = self.buffered:sub(at + 1); return line end
			local s = self:read(deadline and deadline - M.now())
			if not s then
				if self.buffered == '' then return nil end
				local line = self.buffered; self.buffered = ''; return line
			end
			self.buffered = self.buffered .. s
		end
	end
	function child:wait(timeout)
		if self.status then return self.status end
		local status = ffi.new('int[1]'); local deadline = timeout and M.now() + timeout
		while true do
			local n = C.waitpid(self.pid, status, deadline and 1 or 0)
			if n == self.pid then
				self.status = bit.band(status[0], 127) == 0 and bit.rshift(status[0], 8) or 128 + bit.band(status[0], 127)
				return self.status
			end
			assert(n >= 0 or ffi.errno() == 4, 'cannot wait for child')
			if deadline and M.now() >= deadline then return nil end
			M.sleep(10)
		end
	end
	function child:finish(timeout)
		self:closeInput()
		local code = self:wait(timeout or 30)
		if not code then self:terminate(); code = self:wait(1) end
		if not code then self:terminate(9); code = self:wait() end
		if self.output then C.close(self.output); self.output = nil end
		return code
	end
	return child
end

function M.run(argv, opts)
	opts = opts or {}
	local cwd
	if opts.cwd then cwd = M.absolute('.'); assert(C.chdir(opts.cwd) == 0, 'cannot enter ' .. opts.cwd) end
	local ok, child = pcall(M.spawn, argv, opts)
	if cwd then assert(C.chdir(cwd) == 0) end
	if not ok then error(child, 0) end
	local success, out = pcall(function()
		if opts.input then child:write(opts.input); child:closeInput() end
		local chunks, deadline = {}, opts.timeout and M.now() + opts.timeout
		if opts.capture then
			while true do
				local s = child:read(deadline and deadline - M.now()); if not s then break end
				chunks[#chunks + 1] = s
			end
		end
		local code = child:wait(deadline and math.max(0, deadline - M.now()))
		assert(code, 'child timed out')
		if opts.check ~= false then assert(code == 0, argv[1] .. ' exited ' .. code) end
		return {table.concat(chunks), code}
	end)
	if not success then child:terminate(); child:finish(1); error(out, 0) end
	child:finish()
	return out[1], out[2]
end
function M.capture(argv, opts) opts = opts or {}; opts.capture = true; return M.run(argv, opts) end
function M.exec(argv)
	local args, refs = vector(argv); C.execvp(args[0], args)
	error('cannot execute ' .. argv[1] .. ': errno ' .. ffi.errno() .. (refs and '' or ''), 0)
end
function M.mkdir(path, exclusive)
	if exclusive then M.mkdir(M.dirname(path)); assert(C.mkdir(path, 448) == 0, 'output already exists or cannot be created: ' .. path)
	else M.run({'/bin/mkdir', '-p', path}) end
end
function M.json(path, value) M.write(path, M.encode(value) .. '\n') end
function M.sha256(data)
	assert(#data <= 0xffffffff, 'hash input exceeds 4 GiB')
	local digest = ffi.new('unsigned char[32]'); assert(C.CC_SHA256(data, #data, digest) ~= nil)
	local out = {}; for i = 0, 31 do out[#out + 1] = string.format('%02x', digest[i]) end
	return table.concat(out)
end
function M.hash(path) return M.sha256(M.read(path)) end
function M.image_uuid(path)
	local data = M.read(path)
	local function uint(at, n, be)
		assert(at >= 0 and at + n <= #data, 'malformed Mach-O bounds')
		local value = 0
		for i = 0, n - 1 do value = value * 256 + data:byte(at + (be and i or n - i - 1) + 1) end
		assert(value <= 9007199254740991, 'Mach-O offset exceeds exact integer range')
		return value
	end
	local magic = uint(0, 4, true)
	if magic == 0xcafebabe or magic == 0xcafebabf then
		local count, stride, slices = uint(4, 4, true), magic == 0xcafebabf and 32 or 20, {}
		assert(count <= 100 and 8 + count * stride <= #data, 'malformed universal Mach-O table')
		for i = 0, count - 1 do
			local at = 8 + i * stride; local wide = stride == 32 and 8 or 4
			local offset, length = uint(at + 8, wide, true), uint(at + 8 + wide, wide, true)
			assert(offset + length <= #data, 'malformed universal Mach-O slice')
			if uint(at, 4, true) == 0x100000c then
				local slice = {offset, length}; if bit.band(uint(at + 4, 4, true), 0xffffff) == 2 then table.insert(slices, 1, slice) else slices[#slices + 1] = slice end
			end
		end
		assert(slices[1], 'universal Mach-O has no Apple-silicon slice')
		data = data:sub(slices[1][1] + 1, slices[1][1] + slices[1][2])
	end
	assert(#data >= 32 and uint(0, 4) == 0xfeedfacf, 'expected a thin 64-bit Mach-O')
	local count, at = uint(16, 4), 32
	for _ = 1, count do
		local command, size = uint(at, 4), uint(at + 4, 4)
		assert(size >= 8 and at + size <= #data, 'malformed Mach-O load command')
		if command == 0x1b then
			assert(size >= 24, 'malformed UUID command')
			return (data:sub(at + 9, at + 24):gsub('.', function(c) return string.format('%02x', c:byte()) end))
		end
		at = at + size
	end
	error('Mach-O UUID missing', 0)
end
function M.main(fn)
	local ok, err = pcall(fn)
	if not ok then io.stderr:write(arg[0], ': ', tostring(err), '\n'); os.exit(1) end
end
function M.args(...)
	local out = {}
	for _, value in ipairs({...}) do
		if type(value) == 'table' then for _, item in ipairs(value) do out[#out + 1] = tostring(item) end
		else out[#out + 1] = tostring(value) end
	end
	return out
end
function M.trim(s) return s:match('^%s*(.-)%s*$') end
local homebrew
function M.brewprefix()
	if not homebrew then
		local value = os.getenv('HOMEBREW_PREFIX')
		if not value or value == '' then value = M.trim(M.capture({'brew', '--prefix'})) end
		assert(value:sub(1, 1) == '/', 'Homebrew prefix must be absolute')
		homebrew = value
	end
	return homebrew
end
function M.words(s)
	local out, word, quote, escaped, started = {}, '', nil, false, false
	for i = 1, #s do
		local c = s:sub(i, i)
		if escaped then
			if quote == '"' and c ~= '"' and c ~= '\\' then word = word .. '\\' end
			word = word .. c; escaped = false
		elseif c == '\\' and quote ~= "'" then escaped = true; started = true
		elseif quote then if c == quote then quote = nil else word = word .. c end
		elseif c == '"' or c == "'" then quote = c; started = true
		elseif c:match('%s') then
			if started then out[#out + 1] = word; word = ''; started = false end
		else word = word .. c; started = true end
	end
	assert(not quote and not escaped, 'unterminated quoted argument')
	if started then out[#out + 1] = word end
	return out
end
return M
