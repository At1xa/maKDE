#!/usr/bin/env luajit
-- windowserver.lua COMMAND: one request to mkd's WindowServer runtime, for
-- probes and research (outputs-status, outputs-trace, outputs-retire R G B ...,
-- style-set JSON, style-restore, style-status, kawase-on STRENGTH SATURATION
-- NOISE, kawase-status, ...; src/windowserver.c).
local dir = arg[0]:match('^(.*)/') or '.'
local proc = dofile(dir .. '/proc.lua')

local cmd_arg = assert(arg[1], 'usage: windowserver.lua COMMAND')
local root = assert(proc.realpath(dir .. '/..'), 'cannot locate repo root')
local sock = '/var/run/makde/' .. proc.getuid() .. '.sock'
local tmpdir = proc.mkdtemp('/private/tmp/mkd-menubar')

local ok, rc = pcall(function()
	proc.chmod(tmpdir, 493)
	local cmd = {
		root .. '/build/mkd-windowserver',
		cmd_arg,
		root .. '/build/menubar.dylib',
		root .. '/build/assets/panel',
		tmpdir .. '/report',
	}
	local root_bin = root .. '/build/mkd-root'
	local probe = proc.exists(sock) and proc.run({ root_bin, 'run', sock }, { quiet = true }).ok
	if probe then
		local run_cmd = { root_bin, 'run', sock }
		for _, v in ipairs(cmd) do run_cmd[#run_cmd + 1] = v end
		proc.run(run_cmd, { quiet = true })
	else
		local sudo_cmd = { 'sudo' }
		for _, v in ipairs(cmd) do sudo_cmd[#sudo_cmd + 1] = v end
		proc.run(sudo_cmd, { out_path = '/dev/null' })
	end
	local report_path = tmpdir .. '/report'
	if not proc.exists(report_path) then return 1 end
	local report = proc.read_file(report_path)
	io.write(report)
	if report:find('^ERROR:') or report:find('\nERROR:') then return 1 end
	return 0
end)

proc.rm_rf(tmpdir)
if not ok then
	io.stderr:write(tostring(rc), '\n')
	os.exit(1)
end
os.exit(rc)
