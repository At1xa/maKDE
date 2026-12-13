#!/usr/bin/env luajit
local dir = debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.'
local proc = dofile(dir .. '/../scripts/proc.lua')

local root = assert(proc.getcwd())
local prefix = os.getenv('MAK4_PREFIX')
if not prefix or prefix == '' then
	local bin = assert(proc.which('mak4'), 'mak4 not found in PATH')
	prefix = assert(proc.realpath(proc.dirname(bin) .. '/..'))
end
local installed = prefix .. '/libexec/mak4'
local out = 'build/probe/dock-minimize'
proc.mkdir_p(out)

local pg = proc.run({ 'pgrep', '-fl', 'panel-items panel' }, { capture_err = true })
assert(pg.ok, 'The installed panel must be on.')
io.write(pg.out)

local state = (os.getenv('TMPDIR') or '/tmp') .. '/mak4'
local rt = proc.run({
	installed .. '/build/mak4-runtime', installed, state,
	'run', 'dock-background', '0', 'frames-status', installed .. '/assets/panel',
}, { capture_err = true })
assert(rt.ok)
proc.write_file(out .. '/before', rt.out)
assert(rt.out:find('PASS: Dock production retired', 1, true), 'Dock production is not retired')

local fg_res = proc.run({ './build/dock-retirement-client', '--foreground' })
assert(fg_res.ok)
local foreground = fg_res.out:match('^%s*(.-)%s*$')

os.remove(out .. '/client.log')
local op = proc.run({
	'./build/dock-retirement-client',
	root .. '/' .. out .. '/client.log', '--minimize-only', foreground,
}, { capture_err = true })
assert(op.ok, 'dock-retirement-client failed: ' .. (op.err or ''))

local log = proc.read_file(out .. '/client.log')
io.write(log)
for _, expected in ipairs({
	'started_onscreen=1', 'minimized=1', 'minimized_onscreen=0',
	'restored=1', 'restored_onscreen=1', 'restored_buttons=1',
}) do
	assert(('\n' .. log .. '\n'):find('\n' .. expected .. '\n', 1, true),
		'missing expected line: ' .. expected)
end
print('PASS: minimize orders the window out; restore returns it with visible buttons.')
