-- Runtime plumbing for Dock and Finder features. Runtimes named finder-* go
-- into Finder, the rest into the Dock.
local ffi = require('ffi')
package.path = (debug.getinfo(1, 'S').source:match('^@(.*)/') or '.') .. '/?.lua;' .. package.path
local proc = require('proc')
ffi.cdef[[
unsigned char *CC_MD5(const void *, uint32_t, unsigned char *);
int mkdir(const char *, unsigned short);
struct dirent { uint64_t ino, seekoff; uint16_t reclen, namlen; uint8_t type; char name[1024]; };
void *opendir(const char *);
struct dirent *readdir(void *);
int closedir(void *);
]]
local M, root, state = {}
local RUNTIMES = {['dock-background'] = true, ['dock-tile'] = true, ['dock-services'] = true,
	['finder-preview'] = true}
local LLDB_FAST = {
	'settings set symbols.enable-lldb-index-cache true',
	'settings set symbols.enable-external-lookup false',
	'settings set target.preload-symbols false',
	'settings set target.memory-module-load-level minimal',
}
local quiet = {stdout = '/dev/null', stderr = '/dev/null'}

function M.setup(r, s) root, state = r, s; M.call_tool = root .. '/build/dock-call' end
function M.app(name) return name:match('^finder%-') and 'Finder' or 'Dock' end
function M.dylib(name) return root .. '/build/' .. name .. '.dylib' end

local function warn(...) io.stderr:write(...); io.stderr:write('\n') end
local function read(path) local f = io.open(path, 'rb'); if not f then return nil end; local t = f:read('*a'); f:close(); return t end
local function write(path, text) local f = assert(io.open(path, 'w')); assert(f:write(text)); assert(f:close()) end
local function exists(path) local f = io.open(path, 'rb'); if f then f:close() end; return f ~= nil end
local function list(directory, suffix)
	local names, dir = {}, ffi.C.opendir(directory)
	if dir == nil then return names end
	while true do
		local entry = ffi.C.readdir(dir)
		if entry == nil then break end
		local name = ffi.string(entry.name, entry.namlen)
		if name:sub(-#suffix) == suffix and name ~= suffix then names[#names + 1] = name end
	end
	ffi.C.closedir(dir); table.sort(names); return names
end
local function md5(path)
	local data, digest, hex = assert(read(path), 'Cannot read ' .. path), ffi.new('unsigned char[16]'), {}
	ffi.C.CC_MD5(data, #data, digest)
	for i = 0, 15 do hex[#hex + 1] = string.format('%02x', digest[i]) end
	return table.concat(hex)
end
local function cquote(v) return '"' .. v:gsub('\\', '\\\\'):gsub('"', '\\"'):gsub('\n', '\\n'):gsub('\r', '\\r'):gsub('\t', '\\t') .. '"' end
local function extend(dst, src) for _, v in ipairs(src) do dst[#dst + 1] = v end; return dst end
local function build(targets) return (os.getenv('MAK4_BUILT') or '') ~= '' or proc.run(extend({'make', '-s', '-C', root}, targets), {stdout = 2}) == 0 end
function M.call(port, args, io) return proc.run(extend({M.call_tool, port}, args), io) end
local function ping(port) return M.call(port, {'ping'}, quiet) == 0 end
function M.pid(app) local p = proc.find(app); if not p then warn(app, ' is not running.') end; return p end
function M.launched(app)
	for _ = 1, 1000 do local pid = proc.find(app); if pid then return pid end; proc.sleep(0.01) end
	warn(app, ' is not running.')
end
local function record(name) return (read(state .. '/' .. name .. '.loaded') or ''):match('^(%S*)%s*(%S*)') end
function M.loaded(name, pid) local r, p = record(name); return (r == tostring(pid) and p ~= '') and p or nil end
local function mark(name, pid, port)
	local path = state .. '/' .. name .. '.loaded'
	write(path .. '.' .. proc.self, tostring(pid or '') .. ' ' .. port .. '\n')
	assert(os.rename(path .. '.' .. proc.self, path))
end
local function inject(prefix, dylibs, io, async)
	local argv = extend(extend({root .. '/build/mak4-inject'}, prefix), dylibs)
	return async and {pcall(proc.spawn, argv, io)} or proc.run(argv, io)
end
local function lldb_spawn(lines, log)
	local commands = os.tmpname(); write(commands, table.concat(lines, '\n') .. '\n')
	return commands, proc.spawn({'/usr/bin/xcrun', 'lldb', '-x', '-b', '-s', commands}, {stdout = log, stderr = 'stdout'})
end
local function relaunch(app, old, load, dylibs, log)
	if (os.getenv('MAK4_INJECTOR') or 'native') == 'native' then
		local r = inject({'--launch', app, tostring(old or 0)}, dylibs, {stdout = log, stderr = 'stdout'}, true)
		if r[1] then
			if old then
				proc.signal(old, 15)
				for _ = 1, 20 do
					if not proc.alive(old) then break end
					proc.sleep(0.1)
				end
				if proc.alive(old) then proc.signal(old, 9) end
			elseif app == 'Finder' then
				proc.run({'/usr/bin/open', '-b', 'com.apple.finder'}, quiet)
			end
			return proc.wait(r[2]) == 0
		end
	end
	local lines = extend(extend({}, LLDB_FAST), {'process attach --name ' .. app .. ' --waitfor',
		'breakpoint set -n NSApplicationMain', 'process continue', 'breakpoint delete --force'})
	local commands, lldb = lldb_spawn(extend(lines, load), log)
	local ok = true
	if old == nil then proc.wait(lldb) else
		for _ = 1, 100 do
			local found = false
			for _, child in ipairs(proc.children(lldb)) do
				local info = proc.info(child)
				if info and ffi.string(info.comm) == 'debugserver' then found = true; break end
			end
			if found then break end
			proc.sleep(0.05)
		end
		proc.sleep(0.3); proc.signal(old, 15)
		if proc.exited(lldb, 30) then proc.wait(lldb) else
			proc.signal(lldb, 15); proc.wait(lldb); proc.run({'/usr/bin/open', '-b', 'com.apple.finder'}, quiet)
			local new = M.launched(app)
			if new then proc.sleep(1); inject({new}, dylibs, {stdout = log, stderr = 'stdout'}) else ok = false end
		end
	end
	os.remove(commands); return ok
end

function M.load(names, mode, options)
	options, mode = options or {}, mode or '0'
	local dylib = options.dylib and function(_) return options.dylib end or M.dylib
	local app, pid = M.app(names[1])
	if mode ~= 'wait' then
		pid = options.pid or proc.find(app)
		if not pid and (mode == '1' or mode == 'force') then mode = 'wait'
		elseif not pid then M.pid(app); return false end
	end
	local targets = {'build/dock-call', 'build/mak4-inject'}
	for _, name in ipairs(names) do
		local path = dylib(name)
		targets[#targets + 1] = path:sub(1, #root + 1) == root .. '/' and path:sub(#root + 2) or path
	end
	if not build(targets) then return false end
	ffi.C.mkdir(state, 511)
	local all, sums, missing = mode == 'wait' or mode == 'force', {}, {}
	for _, name in ipairs(names) do
		sums[name] = md5(dylib(name))
		local port = 'org.mak4.' .. name .. '-' .. sums[name]
		if mode == '1' and not ping(port) then
			all = true; warn('relaunch ', app, ': ', name, ' runtime not answering (', port, ')')
		end
	end
	for _, name in ipairs(names) do
		local port = 'org.mak4.' .. name .. '-' .. sums[name]
		if not all and ping(port) then
			mark(name, pid, port)
		else
			if mode ~= 'wait' then local old = M.loaded(name, pid); if old then M.call(old, {'release'}, quiet) end end
			local copy = state .. '/' .. name .. '-' .. sums[name] .. '.dylib'
			if not exists(copy) then proc.run({'/bin/cp', dylib(name), copy}) end
			missing[#missing + 1] = {name = name, port = port, dylib = copy}
		end
	end
	if #missing == 0 then return true end
	local load, dylibs = extend({}, LLDB_FAST), {}
	for _, entry in ipairs(missing) do
		dylibs[#dylibs + 1] = entry.dylib
		load[#load + 1] = 'expr -- (void*)dlopen(' .. cquote(entry.dylib) .. ', 2)'
	end
	extend(load, {'process detach', 'quit'})
	local log = os.tmpname()
	local function fail(...) os.remove(log); if select('#', ...) > 0 then warn(...) end; return false end
	if mode == '1' or mode == 'wait' or mode == 'force' then
		if not relaunch(app, mode ~= 'wait' and pid or nil, load, dylibs, log) then
			io.stderr:write(read(log) or '')
			return fail('Could not relaunch ', app, ' with the ', missing[1].name, ' runtime.')
		end
		pid = M.launched(app); if not pid then return fail() end
	else
		local injector = os.getenv('MAK4_INJECTOR') or 'native'
		if injector == 'native' then inject({pid}, dylibs, {stdout = log, stderr = 'stdout'})
		elseif injector == 'lldb' then local c, ch = lldb_spawn(extend({'process attach --pid ' .. pid, 'thread select 1'}, load), log); proc.wait(ch); os.remove(c)
		else return fail('MAK4_INJECTOR must be native or lldb.') end
	end
	for _, entry in ipairs(missing) do
		if not ping(entry.port) then io.stderr:write(read(log) or ''); return fail('Could not load the ', entry.name, ' runtime into ', app, '; no security settings were changed.') end
		mark(entry.name, pid, entry.port)
		for _, file in ipairs(list(state, '.dylib')) do
			local path = state .. '/' .. file
			if file:sub(1, #entry.name + 1) == entry.name .. '-' and path ~= entry.dylib then os.remove(path) end
		end
	end
	os.remove(log); return true
end

function M.run(name, load, args)
	if name == 'finder-preview' and args[1] == 'set' and #args == 1 then args = {'set', root} end
	local app = M.app(name)
	if load and not M.load({name}) then return 1 end
	local pid = M.pid(app); if not pid then return 1 end
	if not exists(M.call_tool) then build({'build/dock-call'}) end
	local port, rc = M.loaded(name, pid), 3
	if port then io.stdout:flush(); rc = M.call(port, args) end
	if rc == 3 then
		for _, v in ipairs(args) do if v == 'restore' then io.write('PASS: not applied in this ', app, ' process.\n'); return 0 end end
		io.write('ERROR: not applied in this ', app, ' process (it may have restarted; run on again).\n'); return 1
	end
	return rc
end

function M.tidy()
	ffi.C.mkdir(state, 511)
	local records, pings, kept = {}, {}, {}
	for _, file in ipairs(list(state, '.loaded')) do
		local name = file:sub(1, -8); local pid, port = record(name)
		local entry = {name = name, path = state .. '/' .. file, port = port}; records[#records + 1] = entry
		local numeric = tonumber(pid)
		if not RUNTIMES[name] then entry.release = true
		elseif not pid:match('^%d+$') or port:sub(1, #name + 10) ~= 'org.mak4.' .. name .. '-' then entry.stale = true
		else
			local path, info, app = proc.path(numeric), proc.info(numeric), '/' .. M.app(name)
			if not path or not info or info.ruid ~= proc.uid or path:sub(-#app) ~= app then entry.stale = true end
		end
		if entry.release or not entry.stale then
			local ok, child = pcall(proc.spawn, {M.call_tool, port, entry.release and 'release' or 'ping'}, quiet)
			pings[entry] = ok and child or false
		end
	end
	for _, entry in ipairs(records) do
		local child = pings[entry]
		if child ~= nil then
			if (child and proc.wait(child)) ~= 0 or entry.release then entry.stale = true end
		end
		if entry.stale then os.remove(entry.path) else kept[entry.port] = true end
	end
	for _, file in ipairs(list(state, '.dylib')) do if not kept['org.mak4.' .. file:sub(1, -7)] then os.remove(state .. '/' .. file) end end
end
return M
