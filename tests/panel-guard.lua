-- The panel supervisor (session.c) never leaves the desktop without both the
-- panel and the native menu bar and Dock: a host that dies unasked has
-- "mak4 panel off" run; a stopped host restores nothing there.
-- The restore program here is touch, run in a scratch directory, so
-- "panel off" leaves the files panel and off behind.
local root = assert(os.getenv('PWD'))
local helper = root .. '/build/panel-session'

local function run(command)
	local pipe = assert(io.popen(command))
	local out = pipe:read('*a')
	pipe:close()
	return out
end

local function exists(path)
	local file = io.open(path)
	if file then file:close() end
	return file ~= nil
end

local function wait(condition)
	for _ = 1, 300 do
		if condition() then return true end
		os.execute('sleep 0.01')
	end
	return condition()
end

local function supervise(dir)
	local pid = tonumber(run(('(cd %s && exec env MAK4_PANEL_STARTUP=0 '
	    .. 'MAK4_PANEL_RESTORE=/usr/bin/touch %s --guard /bin/sleep 30) '
	    .. '>/dev/null 2>&1 & echo $!'):format(dir, helper)))
	local host
	assert(wait(function()
		host = tonumber(run('pgrep -P ' .. pid))
		return host ~= nil
	end), 'supervisor started no host')
	return pid, host
end

local function alive(pid)
	return os.execute('kill -0 ' .. pid .. ' 2>/dev/null') == 0
end

local dir = run('mktemp -d /tmp/mak4-guard.XXXXXX'):gsub('%s+$', '')
local ok, err = pcall(function()
	-- Killed unasked: the native menu bar and Dock come back.
	local pid, host = supervise(dir)
	os.execute('kill -9 ' .. host)
	assert(wait(function() return exists(dir .. '/off') end),
	    'host death restored nothing')
	assert(wait(function() return not alive(pid) end))
	os.remove(dir .. '/off'); os.remove(dir .. '/panel')
	print('PASS: an unasked host death restores the native menu bar and Dock')
	-- Stopped: the host ends with its supervisor, nothing restored here.
	pid, host = supervise(dir)
	os.execute('kill -TERM ' .. pid)
	assert(wait(function() return not alive(pid) and not alive(host) end),
	    'stop left the host running')
	os.execute('sleep 1.2')
	assert(not exists(dir .. '/off'), 'a stop restored the desktop')
	print('PASS: a stopped host ends with its supervisor and restores nothing')
end)
os.execute('rm -rf ' .. dir)
assert(ok, err)
