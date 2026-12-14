#!/usr/bin/env luajit
local R = dofile((arg[0]:match('^(.*)/') or '.') .. '/research.lua')
local ffi = require('ffi')
local out = R.absolute('build/probe/minimize-latency-live')
local state = (os.getenv('TMPDIR') or '/tmp') .. '/mak4'
local function dock(command)
	local loaded = assert(R.read(state .. '/dock-background.loaded'),
	    'dock-background.loaded not found')
	local port = assert(loaded:match('^%s*%d+%s+(%S+)'),
	    'invalid dock-background.loaded')
	return R.capture({'./build/dock-call', port, command, ''})
end
local function waitfor(test, seconds)
	local deadline = R.now() + seconds
	repeat
		if test() then return end
		ffi.C.poll(nil, 0, 20)
	until R.now() > deadline
	error('fixture timed out')
end
R.main(function()
	R.run({'pgrep', '-fl', 'panel-items panel'})
	assert(dock('frames-status'):find('PASS: Dock production retired', 1, true))
	R.mkdir(out .. '/Fixture.app/Contents/MacOS')
	R.run({'cp', 'build/minimize-latency-fixture', out .. '/Fixture.app/Contents/MacOS/fixture'})
	R.write(out .. '/Fixture.app/Contents/Info.plist', [[<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>org.mak4.test.minimize-latency</string>
<key>CFBundleExecutable</key><string>fixture</string>
<key>CFBundlePackageType</key><string>APPL</string>
</dict></plist>
]])
	R.run({'codesign', '--force', '--sign', '-', out .. '/Fixture.app'})
	local foreground = R.trim(R.capture({'build/dock-retirement-client', '--foreground'}))
	local fixture_bin = out .. '/Fixture.app/Contents/MacOS/fixture'
	local function fixture_running()
		local _, code = R.run({'pgrep', '-f', fixture_bin}, {capture = true, check = false})
		return code == 0
	end
	local gate
	local samples = {}
	local ok, err = pcall(function()
		for _, existing in ipairs({false, true}) do
			local name = existing and 'existing' or 'new'
			local report = out .. '/' .. name .. '.log'
			os.remove(report)
			local command = {'open', '-n', out .. '/Fixture.app', '--args', report, '0'}
			if existing then
				gate = out .. '/gate'
				os.remove(gate)
				os.remove(gate .. '.ready')
				dock('frames-restore')
				command[#command + 1] = gate
			end
			R.run(command)
			if existing then
				waitfor(function() return R.exists(gate .. '.ready') end, 5)
				dock('frames-retire')
				R.write(gate, 'go\n')
			end
			waitfor(function()
				if not R.exists(report) then return false end
				local text = R.read(report)
				assert(not text:find('FAIL', 1, true), text)
				return text:find('cycle=6 restored_ms=', 1, true)
			end, 20)
			waitfor(function() return not fixture_running() end, 5)
			local text, count = R.read(report), 0
			for value in text:gmatch('hidden_ms=([%d.]+)') do
				count = count + 1
				samples[#samples + 1] = tonumber(value)
				assert(tonumber(value) >= 150 and tonumber(value) < 1000,
				    name .. ' owner did not complete an animation within its bound: ' .. value)
			end
			assert(count == 6, 'missing minimize measurements')
			print('PASS: ' .. name .. ' owner animates through completion across six cycles')
		end
		table.sort(samples)
		assert(samples[#samples] - samples[1] < 100,
		    'minimize completion varied by at least 100 ms')
	end)
	if not ok then
		pcall(function()
			local status = dock('frames-status')
			R.write(out .. '/failure-status.log', status)
			io.stderr:write(status)
		end)
	end
	if gate then pcall(R.write, gate, 'go\n') end
	pcall(waitfor, function() return not fixture_running() end, 2)
	local restored, why = pcall(dock, 'frames-retire')
	if foreground ~= '' then
		pcall(R.run, {'./build/minimize-latency-fixture', '--activate', foreground}, {check = false})
	end
	assert(restored, why)
	assert(ok, err)
	assert(dock('frames-status'):find('PASS: Dock production retired', 1, true))
end)
