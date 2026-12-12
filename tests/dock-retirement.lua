#!/usr/bin/env luajit
local bit = require('bit')
local dir = debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.'
local proc = dofile(dir .. '/../scripts/proc.lua')
local R = dofile(dir .. '/../scripts/research.lua')

local root = assert(proc.getcwd())
local state = (os.getenv('TMPDIR') or '/tmp'):gsub('/+$', '') .. '/mak4'
proc.mkdir_p(root .. '/build/probe/dock-retirement')
local out = proc.mkdtemp(root .. '/build/probe/dock-retirement/live')
local stem = 'dock-retirement-' .. out:match('[^/]+$')
local port = 'org.mak4.' .. stem
local fixture_pid, restore, autohide, ah_changed = nil, false, nil, false

local function dock_port()
	local rec = assert(proc.read_file(state .. '/dock-background.loaded'),
		'dock-background.loaded missing')
	local _, dp = rec:match('^(%d+)%s+(%S+)')
	return assert(dp, 'dock-background port missing')
end

local function dock(cmd)
	return proc.run({
		root .. '/build/dock-call', dock_port(), cmd, root .. '/assets/panel',
	}, { capture_err = true })
end

local function inspect(cmd)
	return proc.run({ root .. '/build/dock-call', port, cmd }, { capture_err = true })
end

local function must(r, label)
	assert(r.ok, (label or 'command') .. ' failed (' .. r.code .. '): ' .. r.err .. r.out)
	return r.out
end

local ok, err = pcall(function()
	assert(proc.run({ 'pgrep', '-fl', 'panel-items panel' }, { quiet = true }).ok,
		'The installed panel must be on.')
	local before = must(dock('frames-status'), 'frames-status')
	proc.write_file(out .. '/before', before)
	assert(before:find('PASS: Dock production retired', 1, true))
	restore = true
	must(dock('frames-restore'), 'frames-restore')

	autohide = must(proc.run({ root .. '/build/dock-autohide-probe' }), 'dock-autohide-probe'):match('^%s*(.-)%s*$')
	local ah_val = autohide
	local ah_set = proc.run({ root .. '/build/dock-autohide-probe', '0' }, { capture_err = true })
	if ah_set.ok then
		proc.write_file(out .. '/autohide', ah_set.out)
		ah_val = '0'
		ah_changed = true
	else
		proc.write_file(out .. '/autohide', autohide .. '\n')
	end
	proc.write_file(out .. '/' .. stem .. '.dylib', proc.read_file(root .. '/build/dock-retirement-probe.dylib'))

	local dock_pid = assert(tonumber(must(proc.run({ 'pgrep', '-x', 'Dock' }), 'pgrep Dock'):match('%d+')))
	must(proc.run({ root .. '/build/mak4-inject', tostring(dock_pid), out .. '/' .. stem .. '.dylib' }), 'mak4-inject')

	local ready
	for _ = 1, 50 do
		local r = inspect('status')
		if r.ok then ready = r.out; break end
		proc.sleep_ms(100)
	end
	assert(ready, 'dock-retirement-probe did not respond')
	proc.write_file(out .. '/ready', ready)

	local wbefore = must(inspect('remember'), 'remember')
	proc.write_file(out .. '/window-before', wbefore)
	assert(not wbefore:find('window=0x0 ', 1, true))
	assert(not wbefore:find('floor=0x0 ', 1, true))
	assert(not wbefore:find('tiles=0 ', 1, true))
	if ah_val == '0' then
		assert(wbefore:find('current_visible=1 ', 1, true))
		assert(wbefore:find('previous_visible=1 ', 1, true))
	end
	local bmask = assert(tonumber(wbefore:match('mask=(0x%x+)')))
	assert(bit.band(bmask, 0x098003fe) ~= 0)

	must(dock('frames-retire'), 'frames-retire')
	local retired = must(inspect('status'), 'status retired')
	proc.write_file(out .. '/retired', retired)
	assert(retired:find('window=0x0 ', 1, true))
	assert(retired:find('floor=0x0 ', 1, true))
	assert(retired:find('copy=0x0 ', 1, true))
	assert(retired:find('tiles=0 ', 1, true))
	assert(retired:find('current_visible=0 ', 1, true))
	assert(retired:find('previous_visible=0 ', 1, true))
	assert(retired:find('cached_zero=1 ', 1, true))
	local mask = assert(tonumber(retired:match('mask=(0x%x+)')))
	assert(bit.band(mask, 0x098003fe) == 0)
	assert(bit.band(mask, bit.bnot(0x098003fe)) == bit.band(bmask, bit.bnot(0x098003fe)))

	local copy_out = must(inspect('copy'), 'copy')
	proc.write_file(out .. '/copy', copy_out)
	assert(copy_out:find('found=0', 1, true))

	local geom_json = must(proc.run({ root .. '/build/dock-reservation-probe' }), 'dock-reservation-probe')
	proc.write_file(out .. '/geometry.json', geom_json)
	local geom = R.decode(geom_json).rectangle
	local tiling = must(proc.run({ root .. '/build/panel-items', 'tiling', root }), 'panel-items tiling')
	local _, bot_s = tiling:match('(%d+)%s+(%d+)')
	local bot = tonumber(bot_s) or 0
	local screen = must(proc.run({ root .. '/build/panel-items', 'screen', root }), 'panel-items screen')
	local sw_s, sh_s = screen:match('(%d+)%s+(%d+)')
	local sw, sh = tonumber(sw_s), tonumber(sh_s)
	if bot > 0 then
		assert(geom.x == 0 and geom.y == sh - bot and geom.width == sw and geom.height == bot,
			'bottom work-area reservation mismatch in dock-reservation-probe')
	else
		assert(geom.height == 0 and ((geom.x == 0 and geom.y == 0 and geom.width == 0)
			or (geom.x == 0 and geom.y == sh and geom.width == sw)),
			'empty work-area reservation mismatch in dock-reservation-probe')
	end

	local bundle = out .. '/Fixture.app/Contents'
	proc.mkdir_p(bundle .. '/MacOS')
	proc.write_file(bundle .. '/MacOS/fixture', proc.read_file(root .. '/build/dock-retirement-client'))
	proc.chmod(bundle .. '/MacOS/fixture', 493)
	proc.write_file(bundle .. '/Info.plist', [[<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>fixture</string>
<key>CFBundleIdentifier</key><string>org.mak4.dock-retirement-fixture</string>
<key>CFBundleName</key><string>Dock retirement fixture</string>
<key>CFBundlePackageType</key><string>APPL</string>
</dict></plist>
]])
	must(proc.run({ 'codesign', '--force', '--sign', '-', out .. '/Fixture.app' }), 'codesign Fixture.app')
	must(proc.run({ 'open', '-g', '-n', out .. '/Fixture.app', '--args', out .. '/client.log' }), 'open Fixture.app')

	for _ = 1, 60 do
		if proc.exists(out .. '/client.log') and #proc.read_file(out .. '/client.log') > 0 then break end
		proc.sleep_ms(100)
	end
	local clog = proc.read_file(out .. '/client.log')
	fixture_pid = assert(tonumber(clog:match('\npid=(%d+)') or clog:match('^pid=(%d+)')))
	proc.sleep_ms(8500)
	clog = proc.read_file(out .. '/client.log')
	io.write(clog)
	for _, needle in ipairs({
		'minimized=1', 'minimized_onscreen=0', 'restored=1',
		'restored_onscreen=1', 'restored_buttons=1', 'fullscreen=1', 'windowed=1',
	}) do
		assert(('\n' .. clog .. '\n'):find('\n' .. needle .. '\n', 1, true),
			'missing expected fixture line: ' .. needle)
	end
	assert(tonumber(must(proc.run({ 'pgrep', '-x', 'Dock' })):match('%d+')) == dock_pid)

	local trans = must(inspect('status'), 'status transitioned')
	proc.write_file(out .. '/transitioned', trans)
	assert(trans:find('window=0x0 ', 1, true))
	assert(trans:find('floor=0x0 ', 1, true))
	assert(trans:find('tiles=0 ', 1, true))
	assert(trans:find('previous_visible=0 ', 1, true))

	local tref = must(inspect('tile:' .. fixture_pid), 'tile-retired')
	proc.write_file(out .. '/tile-retired', tref)
	assert(tref:find('found=0 ', 1, true))

	local counters = must(dock('frames-status'), 'frames-status counters')
	proc.write_file(out .. '/counters', counters)
	assert(counters:match('held=[1-9]'))

	must(dock('frames-restore'), 'frames-restore 2')
	local trest = must(inspect('tile:' .. fixture_pid), 'tile-restored')
	proc.write_file(out .. '/tile-restored', trest)
	assert(trest:find('found=1 ', 1, true))

	local finder_pid = assert(tonumber(must(proc.run({ 'pgrep', '-x', 'Finder' })):match('%d+')))
	local frest = must(inspect('tile:' .. finder_pid), 'finder-restored')
	proc.write_file(out .. '/finder-restored', frest)
	assert(frest:find('found=1 ', 1, true))

	local rstat = must(inspect('status'), 'status restored')
	proc.write_file(out .. '/restored', rstat)
	assert(not rstat:find('window=0x0 ', 1, true))
	assert(not rstat:find('floor=0x0 ', 1, true))
	assert(rstat:find('previous_visible=0 ', 1, true))
	assert(not rstat:find('tiles=0 ', 1, true))
	local rmask = assert(tonumber(rstat:match('mask=(0x%x+)')))
	assert(bit.band(rmask, 0x098003fe) ~= 0)
	assert(bit.band(rmask, bit.bnot(0x098003fe)) == bit.band(bmask, bit.bnot(0x098003fe)))
	if ah_val == '0' then
		assert(rstat:find('current_visible=1 ', 1, true))
		assert(rmask == bmask)
	end

	must(dock('frames-retire'), 'frames-retire final')

	if ah_val == '0' and proc.run({ root .. '/build/dock-autohide-probe', '1' }, { capture_err = true }).ok then
		must(dock('frames-restore'), 'frames-restore autohide')
		local ahstat = must(inspect('status'), 'status restored autohide')
		proc.write_file(out .. '/restored-autohide', ahstat)
		assert(not ahstat:find('window=0x0 ', 1, true))
		assert(not ahstat:find('floor=0x0 ', 1, true))
		assert(not ahstat:find('tiles=0 ', 1, true))
		assert(ahstat:find('current_visible=[01] '))
		assert(ahstat:find('previous_visible=0 ', 1, true))
		local ahmask = assert(tonumber(ahstat:match('mask=(0x%x+)')))
		assert(bit.band(ahmask, 0x098003fe) ~= 0)
		assert(bit.band(ahmask, bit.bnot(0x098003fe)) == bit.band(bmask, bit.bnot(0x098003fe)))
		must(dock('frames-retire'), 'frames-retire autohide')
	end
	restore = false
end)

local cleanup_ok = true
if ah_changed and autohide and autohide ~= '' then
	if not proc.run({ root .. '/build/dock-autohide-probe', autohide }).ok then cleanup_ok = false end
end
if restore then
	if not dock('frames-retire').ok then cleanup_ok = false end
end
if fixture_pid and proc.kill(fixture_pid, 0) then
	if not proc.kill(fixture_pid, 15) then cleanup_ok = false end
end
print('Dock retirement evidence: ' .. out)
if not ok then
	io.stderr:write(tostring(err), '\n')
	os.exit(1)
end
if not cleanup_ok then os.exit(1) end
print('PASS: Dock strip window, floor and tiles disposed, mouse mask cleared with swipe masks intact, frames held, minimize/fullscreen survived and native Dock reconstructed cleanly.')
