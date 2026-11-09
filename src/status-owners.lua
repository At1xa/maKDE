package.path = (debug.getinfo(1, 'S').source:match('^@(.*)/') or '.') .. '/?.lua;' .. package.path
local proc = require('proc')
local M = {}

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

M.path = proc.path

function M.excluded(path)
	return path == nil or path:find('WindowServer', 1, true) ~= nil
		or path:sub(-12) == '/panel-items'
end

function M.list(tool)
	local cached, text = os.getenv('MAK4_TOP_WINDOWS_FILE')
	if cached and #cached > 0 then
		local file = io.open(cached, 'r')
		if file then
			text = file:read('*a')
			file:close()
		end
	end
	if not text then
		local status
		status, text = proc.capture({tool, '--all'})
		assert(status == 0, tool .. ' could not list status windows (status ' .. status .. ')')
	end
	local owners = {}
	for _, pid in ipairs(M.parse(text)) do
		if not M.excluded(proc.path(pid)) then owners[#owners + 1] = pid end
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
		if pid and pid > 0 and not seen[pid] and proc.alive(pid) then
			seen[pid] = true
			pids[#pids + 1] = pid
		end
	end
	file:close()
	table.sort(pids)
	return pids
end

-- Runs COMMAND VERB --pid PID for every pid at once, output appended to LOG;
-- returns the pids that succeeded and those that failed, both in pid order.
function M.run(command, verb, pids, log)
	local children = {}
	for _, pid in ipairs(pids) do
		local argv = {}
		for i, value in ipairs(command) do argv[i] = value end
		argv[#argv + 1] = verb; argv[#argv + 1] = '--pid'; argv[#argv + 1] = pid
		local ok, child = pcall(proc.spawn, argv, {stdout = log, stderr = 'stdout'})
		children[#children + 1] = {pid = pid, child = ok and child or nil}
	end
	local passed, failed = {}, {}
	for _, entry in ipairs(children) do
		if entry.child and proc.wait(entry.child) == 0 then passed[#passed + 1] = entry.pid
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

function M.batch(command, verb, pids, record, log)
	if #pids == 0 then return true end
	local argv = {}
	for _, value in ipairs(command) do argv[#argv + 1] = value end
	argv[#argv + 1] = verb
	argv[#argv + 1] = '--pids'
	for _, pid in ipairs(pids) do argv[#argv + 1] = tostring(pid) end
	-- A failed batch may have configured some owners before returning.
	M.append(record, pids)
	return proc.run(argv, {stdout = log, stderr = 'stdout'}) == 0
end
return M
