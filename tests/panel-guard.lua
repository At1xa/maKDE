-- The panel supervisor (session.c) never leaves the desktop without both the
-- panel and the native menu bar and Dock: a host that dies unasked has
-- "mkd -p 0" run; a stopped host restores nothing there.
local proc = dofile((debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.') .. '/../scripts/proc.lua')
local root = assert(os.getenv('PWD'))
local helper = root .. '/build/panel-session'

local function wait(condition)
	for _ = 1, 300 do
		if condition() then return true end
		proc.sleep_ms(10)
	end
	return condition()
end

local function write_restore_script(dir)
	local path = dir .. '/restore'
	local f = assert(io.open(path, 'w'))
	f:write(string.format(
		'#!/usr/bin/env luajit\nlocal out = assert(io.open(%q, "w"))\nout:write(arg[1] .. " " .. arg[2])\nout:close()\n',
		dir .. '/restored'))
	f:close()
	assert(proc.run({'chmod', '0755', path}).code == 0, 'chmod failed')
	return path
end

local function supervise(dir, restore, extra_env)
	local env = {MKD_PANEL_STARTUP = '0', MKD_PANEL_RESTORE = restore}
	if extra_env then
		for k, v in pairs(extra_env) do
			env[k] = v ~= false and v or nil
		end
	end
	local child = proc.spawn({helper, '--guard', '/bin/sleep', '30'}, {
		cwd = dir,
		env = env,
		quiet = true,
	})
	local host
	assert(wait(function()
		local r = proc.run({'pgrep', '-P', tostring(child.pid)}, {err_path = '/dev/null'})
		host = tonumber(r.out:match('%d+'))
		return host ~= nil
	end), 'supervisor started no host')
	return child, host
end

local function alive(pid)
	return proc.kill(pid, 0)
end

local dir = proc.mkdtemp('/tmp/mkd-guard')
local ok, err = pcall(function()
	local restore = write_restore_script(dir)
	-- Killed unasked: the native menu bar and Dock come back.
	local sup, host = supervise(dir, restore)
	proc.kill(host, 9)
	assert(wait(function() return proc.exists(dir .. '/restored') end),
	    'host death restored nothing')
	local rf = assert(io.open(dir .. '/restored', 'r'))
	local got = rf:read('*a')
	rf:close()
	assert(got == '-p 0', 'unexpected restore args: ' .. got)
	assert(sup:wait(3000) ~= nil)
	os.remove(dir .. '/restored')
	print('PASS: an unasked host death restores the native menu bar and Dock')
	-- Stopped: the host ends with its supervisor, nothing restored here.
	sup, host = supervise(dir, restore)
	proc.kill(sup.pid, 15)
	assert(sup:wait(3000) ~= nil, 'supervisor did not stop')
	assert(wait(function() return not alive(host) end),
	    'stop left the host running')
	assert(not proc.exists(dir .. '/restored'), 'a stop restored the desktop')
	print('PASS: a stopped host ends with its supervisor and restores nothing')
	-- Published pidfile: an early crash within the startup window still restores.
	local pidfile = dir .. '/host.pid'
	sup, host = supervise(dir, restore, {
		MKD_PANEL_STARTUP = false,
		MKD_PANEL_PIDFILE = pidfile,
	})
	local pf = assert(io.open(pidfile, 'w'))
	pf:write(tostring(sup.pid) .. '\n')
	pf:close()
	proc.kill(host, 9)
	assert(wait(function() return proc.exists(dir .. '/restored') end),
	    'early crash after pidfile publish restored nothing')
	assert(sup:wait(3000) ~= nil)
	os.remove(dir .. '/restored')
	print('PASS: early host crash after pidfile publish restores the desktop')
end)
proc.rm_rf(dir)
assert(ok, err)
