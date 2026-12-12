#!/usr/bin/env luajit
-- live-probe.lua: compact read-only live status snapshot by default, with
-- opt-in readiness-polled panel cycle and ControlCenter restart helpers.
local dir = arg[0]:match('^(.*)/') or '.'
local proc = dofile(dir .. '/proc.lua')
local root = assert(proc.realpath(dir .. '/..'), 'cannot locate repo root')

local usage = table.concat({
	'usage: live-probe.lua [status] [--logs [N]] [--cycle] [--restart-cc] [--with-mba] [--timeout MS]',
	'  (default)       read-only snapshot: processes, mkd -v -p -s, panel-items status',
	'  --logs [N]      include last N lines of active mkd/makde logs in TMPDIR (default 20)',
	'  --cycle         opt-in: toggle mkd -p 0 -> poll off -> mkd -p 1 -> poll ready (restores initial state)',
	'  --restart-cc    opt-in: restart ControlCenter (+ MenuBarAgent with --with-mba) and poll readiness',
	'  --timeout MS    readiness polling deadline in milliseconds (default 5000)',
}, '\n')

local function trim(s)
	return (s or ''):gsub('^%s+', ''):gsub('%s+$', '')
end

local function find_bin(name, fallback)
	local found = proc.which(name)
	if found then return found end
	if fallback and proc.is_exec(fallback) then return fallback end
	return nil
end

local function split_lines(s)
	local out = {}
	for line in (s or ''):gmatch('[^\n]+') do out[#out + 1] = line end
	return out
end

local function pgrep_lines(pattern)
	local r = proc.run({'/usr/bin/pgrep', '-fl', pattern}, {capture = true, capture_err = true})
	if not r.ok then return {} end
	return split_lines(r.out)
end

local function pgrep_pids(exact_name)
	local r = proc.run({'/usr/bin/pgrep', '-x', exact_name}, {capture = true, capture_err = true})
	if not r.ok then return {} end
	local pids = {}
	for line in r.out:gmatch('[^\n]+') do
		local n = tonumber(line)
		if n then pids[#pids + 1] = n end
	end
	return pids
end

local function poll_until(pred, timeout_ms)
	local deadline = proc.now_ms() + timeout_ms
	while true do
		local val = pred()
		if val then return true, val end
		if proc.now_ms() >= deadline then return false, nil end
		proc.sleep_ms(50)
	end
end

local function panel_running()
	return #pgrep_lines('panel-items panel') > 0
end

local function tail_logs(limit)
	local dirs = {proc.tmpdir()}
	if dirs[1] ~= '/tmp' then dirs[#dirs + 1] = '/tmp' end
	local found = {}
	for _, d in ipairs(dirs) do
		local entries = proc.ls(d) or {}
		for _, name in ipairs(entries) do
			if name:match('%.log$') and (name:find('mkd', 1, true) or name:find('makde', 1, true)) then
				found[#found + 1] = d .. '/' .. name
			end
		end
	end
	if #found == 0 then
		print('[logs] none found in ' .. proc.tmpdir())
		return
	end
	for _, path in ipairs(found) do
		local ok, data = pcall(proc.read_file, path)
		if ok and #data > 0 then
			local lines = split_lines(data)
			local start = math.max(1, #lines - limit + 1)
			print(string.format('[log] %s (%d lines, showing %d..%d)', path, #lines, start, #lines))
			for i = start, #lines do print('  ' .. lines[i]) end
		end
	end
end

local function print_status(log_lines)
	local mkd = find_bin('mkd', root .. '/build/mkd')
	local panel_items = find_bin('panel-items', root .. '/build/panel-items')

	local procs = pgrep_lines('panel-items panel')
	print('[panel-proc] ' .. (#procs > 0 and table.concat(procs, ' | ') or 'not running'))
	local cc = pgrep_pids('ControlCenter')
	local mba = pgrep_pids('MenuBarAgent')
	print(string.format('[native-pids] ControlCenter=%s MenuBarAgent=%s',
		#cc > 0 and table.concat(cc, ',') or 'none',
		#mba > 0 and table.concat(mba, ',') or 'none'))

	if mkd then
		local r = proc.run({mkd, '-v', '-p', '-s'}, {capture = true, capture_err = true, timeout_ms = 5000})
		local text = trim((r.out or '') .. (r.err ~= '' and ('\n' .. r.err) or ''))
		print('[mkd -v -p -s] exit=' .. tostring(r.code))
		for _, line in ipairs(split_lines(text)) do print('  ' .. line) end
	else
		print('[mkd] not found in PATH or build/mkd')
	end

	if panel_items and #procs > 0 then
		local r = proc.run({panel_items, 'status'}, {capture = true, capture_err = true, timeout_ms = 5000})
		local lines = split_lines(r.out)
		local cap = math.min(#lines, 15)
		print(string.format('[panel-items status] exit=%d lines=%d', r.code, #lines))
		for i = 1, cap do print('  ' .. lines[i]) end
		if #lines > cap then print(string.format('  ... (%d more)', #lines - cap)) end
	end

	if log_lines and log_lines > 0 then tail_logs(log_lines) end
end

local function run_cycle(timeout_ms)
	local mkd = assert(find_bin('mkd', root .. '/build/mkd'), 'mkd binary not found')
	local was_running = panel_running()
	local ok, err = pcall(function()
		local r0 = proc.run({mkd, '-p', '0'}, {capture = true, capture_err = true, timeout_ms = timeout_ms})
		assert(r0.ok, 'mkd -p 0 failed: ' .. trim(r0.err ~= '' and r0.err or r0.out))
		local down = poll_until(function() return not panel_running() end, timeout_ms)
		assert(down, 'panel-items panel did not stop within ' .. timeout_ms .. 'ms')
		print('[cycle] panel stopped')

		local r1 = proc.run({mkd, '-p', '1'}, {capture = true, capture_err = true, timeout_ms = timeout_ms})
		assert(r1.ok, 'mkd -p 1 failed: ' .. trim(r1.err ~= '' and r1.err or r1.out))
		local up = poll_until(panel_running, timeout_ms)
		assert(up, 'panel-items panel did not start within ' .. timeout_ms .. 'ms')
		print('[cycle] panel started')
	end)
	if not was_running and panel_running() then
		proc.run({mkd, '-p', '0'}, {quiet = true, timeout_ms = timeout_ms})
		poll_until(function() return not panel_running() end, timeout_ms)
		print('[cycle] restored initial off state')
	end
	if not ok then error(err, 0) end
end

local function run_restart_cc(with_mba, timeout_ms)
	local targets = {'ControlCenter'}
	if with_mba then targets[#targets + 1] = 'MenuBarAgent' end
	local before = {}
	for _, name in ipairs(targets) do
		before[name] = table.concat(pgrep_pids(name), ',')
	end
	local argv = {'/usr/bin/killall'}
	for _, name in ipairs(targets) do argv[#argv + 1] = name end
	proc.run(argv, {quiet = true, timeout_ms = 5000})
	for _, name in ipairs(targets) do
		local ok = poll_until(function()
			local cur = pgrep_pids(name)
			return #cur > 0 and table.concat(cur, ',') ~= before[name]
		end, timeout_ms)
		print(string.format('[restart] %s respawned=%s pids=%s',
			name, tostring(ok), table.concat(pgrep_pids(name), ',')))
	end
end

local do_cycle, do_restart_cc, with_mba = false, false, false
local log_lines, timeout_ms = nil, 5000
local i = 1
while i <= #arg do
	local a = arg[i]
	if a == '-h' or a == '--help' then
		print(usage)
		os.exit(0)
	elseif a == 'status' or a == '--status' then
		-- default
	elseif a == '--cycle' then
		do_cycle = true
	elseif a == '--restart-cc' then
		do_restart_cc = true
	elseif a == '--with-mba' then
		with_mba = true
	elseif a == '--logs' then
		local next_n = tonumber(arg[i + 1])
		if next_n and next_n > 0 then
			log_lines = math.floor(next_n)
			i = i + 1
		else
			log_lines = 20
		end
	elseif a == '--timeout' then
		i = i + 1
		local n = tonumber(arg[i])
		assert(n and n > 0, '--timeout requires positive milliseconds')
		timeout_ms = math.floor(n)
	else
		io.stderr:write('unknown argument: ' .. a .. '\n' .. usage .. '\n')
		os.exit(2)
	end
	i = i + 1
end

if do_restart_cc then run_restart_cc(with_mba, timeout_ms) end
if do_cycle then run_cycle(timeout_ms) end
print_status(log_lines)
