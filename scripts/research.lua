local proc = dofile((debug.getinfo(1, "S").source:sub(2):match("^(.*)/") or ".") .. "/proc.lua")
local ffi = require("ffi")
ffi.cdef[[
int execvp(const char *, char **);
]]
local C, M = ffi.C, {}
M.null = setmetatable({}, { __json = "null" })

function M.encode(v)
	local function quote(s)
		return '"' .. s:gsub('[%z\1-\31\\"]', function(c)
			return (c == '"' or c == '\\') and ('\\' .. c) or string.format('\\u%04x', c:byte())
		end) .. '"'
	end
	local function encode(x, depth)
		assert(depth < 128, "JSON nesting too deep")
		if x == M.null then return 'null' end
		local t = type(x)
		if t == 'string' then return quote(x) end
		if t == 'boolean' then return tostring(x) end
		if t == 'number' then assert(x == x and math.abs(x) ~= math.huge, "non-finite JSON number"); return string.format('%.17g', x) end
		assert(t == 'table', "invalid JSON value")
		local out, keys = {}, {}
		if #x > 0 then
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

M.read = proc.read_file
M.write = proc.write_file
M.exists = proc.exists
M.dirname = proc.dirname
M.sha256 = proc.sha256

function M.absolute(path)
	local p = proc.realpath(path)
	if p then return p end
	if path:sub(1, 1) ~= '/' then path = assert(proc.getcwd()) .. '/' .. path end
	local parts = {}
	for part in path:gmatch('[^/]+') do
		if part == '..' then table.remove(parts) elseif part ~= '.' then parts[#parts + 1] = part end
	end
	return '/' .. table.concat(parts, '/')
end

M.root = M.absolute(M.dirname(debug.getinfo(1, 'S').source:sub(2)) .. '/..')
M.localdir = os.getenv('MKD_RESEARCH') or M.absolute((os.getenv('HOME') or M.root) .. '/Library/mkd-re')
function M.setenv(key, value) assert(C.setenv(key, value, 1) == 0, 'cannot set ' .. key) end
function M.mkdir(path) proc.mkdir_p(path) end
function M.json(path, value) M.write(path, M.encode(value) .. '\n') end
function M.hash(path) return proc.sha256(proc.read_file(path)) end
function M.main(fn) local ok, err = pcall(fn); if not ok then io.stderr:write(arg[0], ': ', tostring(err), '\n'); os.exit(1) end end
function M.trim(s) return s:match('^%s*(.-)%s*$') end

function M.spawn(argv, opts)
	opts = opts or {}
	return proc.spawn(argv, {
		out = opts.out, err = opts.err, append = opts.append,
		pgroup = opts.group or opts.pgroup, cwd = opts.cwd,
	})
end

function M.run(argv, opts)
	opts = opts or {}
	local r = proc.run(argv, {
		cwd = opts.cwd, stdin = opts.input, out = opts.out, err = opts.err,
		append = opts.append, capture_out = opts.capture or false,
		inherit = not opts.capture and not opts.out and not opts.err,
		timeout_ms = opts.timeout and opts.timeout * 1000 or nil,
	})
	assert(not r.timed_out, 'child timed out')
	if opts.check ~= false then assert(r.ok, argv[1] .. ' exited ' .. r.code) end
	return r.out, r.code
end

function M.capture(argv, opts)
	opts = opts or {}
	opts.capture = true
	return M.run(argv, opts)
end

function M.exec(argv)
	local refs, ptrs = {}, ffi.new('char *[?]', #argv + 1)
	for i, s in ipairs(argv) do
		assert(type(s) == 'string' and not s:find('\0', 1, true), 'invalid process argument')
		refs[i] = ffi.new('char[?]', #s + 1, s)
		ptrs[i - 1] = refs[i]
	end
	C.execvp(ptrs[0], ptrs)
	error('cannot execute ' .. argv[1] .. ': errno ' .. ffi.errno() .. (refs and '' or ''), 0)
end

function M.args(...)
	local out = {}
	for _, value in ipairs({...}) do
		if type(value) == 'table' then
			for _, item in ipairs(value) do out[#out + 1] = tostring(item) end
		else
			out[#out + 1] = tostring(value)
		end
	end
	return out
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
		elseif c:match('%s') then if started then out[#out + 1] = word; word = ''; started = false end
		else word = word .. c; started = true end
	end
	assert(not quote and not escaped, 'unterminated quoted argument')
	if started then out[#out + 1] = word end
	return out
end

return M
