-- Runtime plumbing for the Dock, Finder and status-icon features. Runtimes named
-- finder-* go into Finder, menubar-icons-* into ControlCenter and
-- TextInputMenuAgent, the rest into the Dock.
--
-- The native Mach loader loads ordinary runtimes; LLDB handles launch-time loads.
-- Every command after loading goes through build/dock-call to the port the
-- runtime opened (port.hpp). Runtimes load from a content-hashed copy, so a
-- rebuilt runtime is a new image on its own port; the older build is released first.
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
local M = {}
local root, state

-- Runtimes mak4 still has; state for anything else is left from older versions.
local RUNTIMES = {['dock-background'] = true, ['dock-tile'] = true, ['dock-services'] = true,
	['finder-preview'] = true, ['menubar-icons-cc'] = true, ['menubar-icons-input'] = true}

-- Trim lldb's attach: cache the symbol index, skip Spotlight dSYM lookups and
-- eager symbol parsing (only dlopen is called). The ~2.4 s symbol-vendor floor
-- is paid once per Dock process, not per command.
local LLDB_FAST = {
	'settings set symbols.enable-lldb-index-cache true',
	'settings set symbols.enable-external-lookup false',
	'settings set target.preload-symbols false',
	'settings set target.memory-module-load-level minimal',
}

function M.setup(r, s)
	root, state = r, s
	M.call_tool = root .. '/build/dock-call'
end

function M.app(name)
	if name:match('^finder%-') then return 'Finder' end
	if name == 'menubar-icons-cc' then return 'ControlCenter' end
	if name == 'menubar-icons-input' then return 'TextInputMenuAgent' end
	return 'Dock'
end

-- The two menubar-icons runtimes are one library; their copies (and ports) differ by name.
function M.dylib(name)
	if name:match('^menubar%-icons%-') then return root .. '/build/menubar-icons.dylib' end
	return root .. '/build/' .. name .. '.dylib'
end

local function warn(...) io.stderr:write(...); io.stderr:write('\n') end

local function read(path)
	local file = io.open(path, 'rb')
	if not file then return nil end
	local text = file:read('*a')
	file:close()
	return text
end

local function write(path, text)
	local file = assert(io.open(path, 'w'))
	assert(file:write(text))
	assert(file:close())
end

local function exists(path)
	local file = io.open(path, 'rb')
	if file then file:close() end
	return file ~= nil
end

local function list(directory, suffix)
	local names, dir = {}, ffi.C.opendir(directory)
	if dir == nil then return names end
	while true do
		local entry = ffi.C.readdir(dir)
		if entry == nil then break end
		local name = ffi.string(entry.name, entry.namlen)
		if name:sub(-#suffix) == suffix and name ~= suffix then names[#names + 1] = name end
	end
	ffi.C.closedir(dir)
	table.sort(names)
	return names
end

local function md5(path)
	local data = assert(read(path), 'Cannot read ' .. path)
	local digest = ffi.new('unsigned char[16]')
	ffi.C.CC_MD5(data, #data, digest)
	local hex = {}
	for i = 0, 15 do hex[#hex + 1] = string.format('%02x', digest[i]) end
	return table.concat(hex)
end

local function cquote(value)
	value = value:gsub('\\', '\\\\'):gsub('"', '\\"'):gsub('\n', '\\n'):gsub('\r', '\\r'):gsub('\t', '\\t')
	return '"' .. value .. '"'
end

-- make TARGET... unless "mak4 on/off/status" already built everything (MAK4_BUILT):
-- parallel features must not rebuild, or hash, a dylib another job is writing.
local function build(targets)
	if (os.getenv('MAK4_BUILT') or '') ~= '' then return true end
	local argv = {'make', '-s', '-C', root}
	for _, target in ipairs(targets) do argv[#argv + 1] = target end
	return proc.run(argv, {stdout = 2}) == 0
end

local quiet = {stdout = '/dev/null', stderr = '/dev/null'}

function M.call(port, args, io)
	local argv = {M.call_tool, port}
	for _, value in ipairs(args) do argv[#argv + 1] = value end
	return proc.run(argv, io)
end

local function ping(port) return M.call(port, {'ping'}, quiet) == 0 end

-- The running app's pid, now: an app that is not running (Finder after Cmd-Q) fails at once.
function M.pid(app)
	local pid = proc.find(app)
	if not pid then warn(app, ' is not running.') end
	return pid
end

-- The pid of an app mak4 has just relaunched, waiting up to 10 s for it to appear.
-- launchd starts it within tens of milliseconds; the process table is cheap to read.
function M.launched(app)
	for _ = 1, 1000 do
		local pid = proc.find(app)
		if pid then return pid end
		proc.sleep(0.01)
	end
	warn(app, ' is not running.')
	return nil
end

local function record(name)
	local text = read(state .. '/' .. name .. '.loaded') or ''
	return text:match('^(%S*)%s*(%S*)')
end

-- The port of the NAME runtime loaded in app PID, if any.
function M.loaded(name, pid)
	local recorded, port = record(name)
	if recorded == tostring(pid) and port ~= '' then return port end
	return nil
end

-- Atomic, because parallel features read the record.
local function mark(name, pid, port)
	local path = state .. '/' .. name .. '.loaded'
	write(path .. '.' .. proc.self, tostring(pid or '') .. ' ' .. port .. '\n')
	assert(os.rename(path .. '.' .. proc.self, path))
end

-- Quits APP (launchd starts it again) and loads in the new process as it reaches
-- NSApplicationMain, before it has drawn anything. Falls back to loading into the
-- relaunched app late if the early stop is missed. OLD nil quits nothing and
-- waits for the next launch, however long it takes.
local function relaunch(app, old, load, dylibs, log)
	-- The native loader catches the new process once its libSystem is
	-- initialized (mak4-inject --launch), before the app's own code runs and
	-- well before it draws; no debugger start-up or attach wait.
	-- With OLD nil it takes the next launch, within the loader's 10 s.
	if (os.getenv('MAK4_INJECTOR') or 'native') == 'native' then
		local argv = {root .. '/build/mak4-inject', '--launch', app, tostring(old or 0)}
		for _, dylib in ipairs(dylibs) do argv[#argv + 1] = dylib end
		local ok, catcher = pcall(proc.spawn, argv, {stdout = log, stderr = 'stdout'})
		if ok then
			if old then proc.signal(old, 15) end
			return proc.wait(catcher) == 0
		end
	end
	local commands = os.tmpname()
	local lines = {}
	for _, line in ipairs(LLDB_FAST) do lines[#lines + 1] = line end
	lines[#lines + 1] = 'process attach --name ' .. app .. ' --waitfor'
	lines[#lines + 1] = 'breakpoint set -n NSApplicationMain'
	lines[#lines + 1] = 'process continue'
	lines[#lines + 1] = 'breakpoint delete --force'
	for _, line in ipairs(load) do lines[#lines + 1] = line end
	write(commands, table.concat(lines, '\n') .. '\n')
	local lldb = proc.spawn({'/usr/bin/xcrun', 'lldb', '-x', '-b', '-s', commands},
		{stdout = log, stderr = 'stdout'})
	local ok = true
	if old == nil then
		proc.wait(lldb)
	else
		-- lldb must be waiting before the new process appears: its debugserver runs
		-- the wait (it starts ~0.1 s in), and the attach request follows straight after.
		-- debugserver is lldb's grandchild; no kqueue event names it, so poll.
		for _ = 1, 100 do
			local found = false
			for _, child in ipairs(proc.children(lldb)) do
				local info = proc.info(child)
				if info and ffi.string(info.comm) == 'debugserver' then found = true end
			end
			if found then break end
			proc.sleep(0.05)
		end
		-- Settle time for lldb to send attach --waitfor once debugserver exists;
		-- nothing observable marks it.
		proc.sleep(0.3)
		proc.signal(old, 15)
		local done = proc.exited(lldb, 30)
		if done then proc.wait(lldb) end
		if not done then -- missed the launch (or it never relaunched)
			proc.signal(lldb, 15)
			proc.wait(lldb)
			proc.run({'/usr/bin/open', '-b', 'com.apple.finder'}, quiet)
			local new = M.launched(app)
			if new then
				proc.sleep(1) -- no readiness signal for a fresh Finder: let it finish launching
				local argv = {root .. '/build/mak4-inject', new}
				for _, dylib in ipairs(dylibs) do argv[#argv + 1] = dylib end
				proc.run(argv, {stdout = log, stderr = 'stdout'})
			else
				ok = false
			end
		end
	end
	os.remove(commands)
	return ok
end

-- Makes sure the current build of each runtime is loaded in its app (all NAMEs
-- share one), loading all missing libraries in one invocation. MODE '1' (Finder)
-- restarts the app and loads while it launches if a runtime is missing; 'wait'
-- waits for the app's next launch and loads into that; 'force' always relaunches.
-- OPTIONS.pid and OPTIONS.dylib replace the app's pid and the runtime library.
function M.load(names, mode, options)
	options = options or {}
	mode = mode or '0'
	local dylib = options.dylib and function(_) return options.dylib end or M.dylib
	local app = M.app(names[1])
	local pid
	if mode ~= 'wait' then
		pid = options.pid or proc.find(app)
		-- An app mak4 has just restarted can still be held back by launchd's
		-- throttle; a relaunching load takes its next launch instead.
		if not pid and (mode == '1' or mode == 'force') then
			mode = 'wait'
		elseif not pid then
			M.pid(app) -- says it is not running
			return false
		end
	end
	local targets = {'build/dock-call', 'build/mak4-inject'}
	for _, name in ipairs(names) do
		local path = dylib(name)
		targets[#targets + 1] = path:sub(1, #root + 1) == root .. '/' and path:sub(#root + 2) or path
	end
	if not build(targets) then return false end
	ffi.C.mkdir(state, 511)
	-- A relaunch drops every runtime, so if any is missing all of them are loaded again.
	local all = mode == 'wait' or mode == 'force'
	local sums = {}
	for _, name in ipairs(names) do sums[name] = md5(dylib(name)) end
	if mode == '1' then
		for _, name in ipairs(names) do
			local port = 'org.mak4.' .. name .. '-' .. sums[name]
			if not ping(port) then
				all = true
				warn('relaunch ', app, ': ', name, ' runtime not answering (', port, ')')
			end
		end
	end
	local missing = {}
	for _, name in ipairs(names) do
		local port = 'org.mak4.' .. name .. '-' .. sums[name]
		if not all and ping(port) then
			mark(name, pid, port)
		else
			if mode ~= 'wait' then
				local old = M.loaded(name, pid)
				if old then M.call(old, {'release'}, quiet) end
			end
			local copy = state .. '/' .. name .. '-' .. sums[name] .. '.dylib'
			if not exists(copy) then proc.run({'/bin/cp', dylib(name), copy}) end
			missing[#missing + 1] = {name = name, port = port, dylib = copy}
		end
	end
	if #missing == 0 then return true end
	local load, dylibs = {}, {}
	for _, line in ipairs(LLDB_FAST) do load[#load + 1] = line end
	for _, entry in ipairs(missing) do
		dylibs[#dylibs + 1] = entry.dylib
		load[#load + 1] = 'expr -- (void*)dlopen(' .. cquote(entry.dylib) .. ', 2)'
	end
	load[#load + 1] = 'process detach'
	load[#load + 1] = 'quit'
	local log = os.tmpname()
	local function fail(...)
		os.remove(log)
		if select('#', ...) > 0 then warn(...) end
		return false
	end
	if mode == '1' or mode == 'wait' or mode == 'force' then
		relaunch(app, mode ~= 'wait' and pid or nil, load, dylibs, log)
		pid = M.launched(app)
		if not pid then return fail() end
	else
		local injector = os.getenv('MAK4_INJECTOR') or 'native'
		-- A loader error can follow a successful dlopen (it could not confirm its
		-- worker thread exited, say); the port check below decides.
		if injector == 'native' then
			local argv = {root .. '/build/mak4-inject', pid}
			for _, path in ipairs(dylibs) do argv[#argv + 1] = path end
			proc.run(argv, {stdout = log, stderr = 'stdout'})
		elseif injector == 'lldb' then
			local commands = os.tmpname()
			write(commands, 'process attach --pid ' .. pid .. '\nthread select 1\n'
				.. table.concat(load, '\n') .. '\n')
			proc.run({'/usr/bin/xcrun', 'lldb', '-x', '-b', '-s', commands}, {stdout = log, stderr = 'stdout'})
			os.remove(commands)
		else
			return fail('MAK4_INJECTOR must be native or lldb.')
		end
	end
	for _, entry in ipairs(missing) do
		if not ping(entry.port) then
			io.stderr:write(read(log) or '')
			return fail('Could not load the ', entry.name, ' runtime into ', app,
				'; no security settings were changed.')
		end
		mark(entry.name, pid, entry.port)
		for _, file in ipairs(list(state, '.dylib')) do
			local path = state .. '/' .. file
			if file:sub(1, #entry.name + 1) == entry.name .. '-' and path ~= entry.dylib then
				os.remove(path)
			end
		end
	end
	os.remove(log)
	return true
end

-- Runs ARGS in the NAME runtime, printing its report; LOAD loads the runtime
-- first (applying). Otherwise an app without it has nothing to verify or restore.
function M.run(name, load, args)
	if name == 'finder-preview' and args[1] == 'set' and #args == 1 then
		args = {'set', root}
	end
	local app = M.app(name)
	if load and not M.load({name}) then return 1 end
	local pid = M.pid(app)
	if not pid then return 1 end
	if not exists(M.call_tool) then build({'build/dock-call'}) end
	local port, rc = M.loaded(name, pid), 3
	if port then
		io.stdout:flush()
		rc = M.call(port, args)
	end
	if rc == 3 then -- no runtime in this process (never loaded, or the app restarted)
		for _, value in ipairs(args) do
			if value == 'restore' then
				io.write('PASS: not applied in this ', app, ' process.\n')
				return 0
			end
		end
		io.write('ERROR: not applied in this ', app, ' process (it may have restarted; run on again).\n')
		return 1
	end
	return rc
end

-- Drops records of dead processes and removed runtimes (releasing any still
-- loaded), and runtime copies no record points at.
function M.tidy()
	ffi.C.mkdir(state, 511)
	local records, pings = {}, {}
	for _, file in ipairs(list(state, '.loaded')) do
		local name = file:sub(1, -8)
		local pid, port = record(name)
		local entry = {name = name, path = state .. '/' .. file, port = port}
		records[#records + 1] = entry
		local numeric = tonumber(pid)
		if not RUNTIMES[name] then
			entry.release = true
		elseif not pid:match('^%d+$') or port:sub(1, #name + 10) ~= 'org.mak4.' .. name .. '-' then
			entry.stale = true
		else
			local path, info = proc.path(numeric), proc.info(numeric)
			local app = '/' .. M.app(name)
			if not path or not info or info.ruid ~= proc.uid or path:sub(-#app) ~= app then
				entry.stale = true
			end
		end
		-- Pings and releases run at once; each takes milliseconds.
		if entry.release or not entry.stale then
			local verb = entry.release and 'release' or 'ping'
			local ok, child = pcall(proc.spawn, {M.call_tool, port, verb}, quiet)
			pings[entry] = ok and child or false
		end
	end
	for _, entry in ipairs(records) do
		local child = pings[entry]
		if child ~= nil then
			local answered = child and proc.wait(child) == 0
			if entry.release or not answered then entry.stale = true end
		end
		if entry.stale then os.remove(entry.path) end
	end
	local kept = {}
	for _, entry in ipairs(records) do
		if not entry.stale then kept[entry.port] = true end
	end
	for _, file in ipairs(list(state, '.dylib')) do
		if not kept['org.mak4.' .. file:sub(1, -7)] then os.remove(state .. '/' .. file) end
	end
end
return M
