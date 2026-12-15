#!/usr/bin/env luajit
local proc = dofile((debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.') .. '/../scripts/proc.lua')

local root = assert(proc.getcwd(), 'cannot determine working directory')
local program = root .. '/build/panel-items'
proc.mkdir_p(root .. '/build/probe')
local directory = proc.mkdtemp(root .. '/build/probe/server-settings')

local function cleanup()
	proc.rm_rf(directory)
end

local cfg_path = directory .. '/config.json'

local function run_items(args, cfg, cwd)
	local argv = { program }
	for _, a in ipairs(args) do argv[#argv + 1] = a end
	local env = {}
	if cfg == false then
		env.MKD_MENU_CONFIG = false
	else
		env.MKD_MENU_CONFIG = cfg or cfg_path
	end
	return proc.run(argv, { env = env, cwd = cwd, capture_err = true })
end

local function out_of(args, cfg, cwd)
	local r = run_items(args, cfg, cwd)
	assert(r.ok, 'command failed: ' .. table.concat(args, ' ') .. '\n' .. r.err)
	return (r.out:gsub('\n+$', ''))
end

local function check()
	local bg = out_of({ 'background', root })
	local blur = out_of({ 'blur', root })
	local tiling = out_of({ 'tiling', root })
	local screen = out_of({ 'screen', root })
	local expected = 'outputs-retire ' .. bg .. ' ' .. tiling .. ' ' .. screen .. '\n'
		.. 'kawase-on ' .. blur .. '\n'
		.. 'overview-tiling ' .. tiling .. '\n'
	local r = run_items({ 'server-settings', root })
	assert(r.ok and r.out == expected,
		'server-settings mismatch:\nexpected:\n' .. expected .. '\nactual:\n' .. r.out)
end

local function strip(want)
	local got = out_of({ 'bar', root })
	assert(got == want, 'FAIL: companion strip is not ' .. want .. ', got: ' .. got)
end

local ok, err = pcall(function()
	proc.write_file(cfg_path, '{}\n')
	check()

	proc.write_file(cfg_path,
		'{"location":"bottom","floating":true,"thickness":48,"background":[0.3,0.2,0.1],"blurStrength":1}\n')
	check()
	strip('0')
	assert(out_of({ 'tiling', root }) == '0 48')

	proc.write_file(cfg_path,
		'{"floating":true,"thickness":36,"blurStrength":7,"saturation":200,"noiseStrength":3}\n')
	check()
	strip('36')
	assert(out_of({ 'tiling', root }) == '36 0')

	proc.write_file(cfg_path, '{"thickness":36}\n')
	strip('36')
	assert(run_items({ 'configure', root, directory .. '/resized.json', '64' }).ok)
	assert(out_of({ 'size', root }, directory .. '/resized.json') == '64')
	assert(out_of({ 'size', root }) == '36')

	local rel = directory:gsub('^' .. root:gsub('([%^%$%(%)%%%.%[%]%*%+%-%?])', '%%%1') .. '/', '')
	assert(out_of({ 'size', root }, rel .. '/config.json') == '36')

	proc.mkdir_p(directory .. '/config')
	proc.write_file(directory .. '/config/panel.json', proc.read_file(cfg_path))
	assert(out_of({ 'size', directory }, false) == '36')

	proc.write_file(cfg_path, '{"blurStrength":0}\n')
	local bg = out_of({ 'background', root })
	local tiling = out_of({ 'tiling', root })
	local screen = out_of({ 'screen', root })
	local expected = 'outputs-retire ' .. bg .. ' ' .. tiling .. ' ' .. screen .. '\n'
		.. 'kawase-off\n'
		.. 'overview-tiling ' .. tiling .. '\n'
	local ss = run_items({ 'server-settings', root })
	assert(ss.ok and ss.out == expected)

	assert(run_items({ 'set', root, cfg_path, 'opacity', 'translucent' }).ok)
	assert(out_of({ 'get', root, 'opacity' }) == 'translucent')
	assert(run_items({ 'set', root, cfg_path, 'blur', 'off' }).code == 2)
	assert(run_items({ 'get', root, 'bogus' }).code == 2)
	assert(run_items({ 'set', root, cfg_path, 'blur', '0' }).ok)
	assert(out_of({ 'get', root, 'blur' }) == '0')
	assert(run_items({ 'set', root, cfg_path, 'blur', '7' }).ok)
	assert(out_of({ 'get', root, 'blur' }) == '7')
	assert(run_items({ 'set', root, cfg_path, 'noise', '3' }).ok)
	assert(out_of({ 'get', root, 'noise' }) == '3')
	assert(run_items({ 'set', root, cfg_path, 'contrast', '0' }).ok)
	assert(out_of({ 'get', root, 'contrast' }) == '0')
	local b0 = out_of({ 'blur', root })
	assert(b0:find(' 1000 ', 1, true) and b0:sub(-10) == ' 1000 1000',
		'FAIL: contrast 0 should emit identity matrix, got: ' .. b0)
	assert(run_items({ 'set', root, cfg_path, 'contrast', '1' }).ok)
	assert(out_of({ 'get', root, 'contrast' }) == '1')
	assert(run_items({ 'set', root, cfg_path, 'contrast', '0.45', '0.6', '1.7' }).ok)
	assert(out_of({ 'get', root, 'contrast' }) == '0.45 0.6 1.7')
	assert(out_of({ 'blur', root }) == '7 1700 3 450 600')
	assert(run_items({ 'set', root, cfg_path, 'contrast', 'reset' }).ok)
	assert(out_of({ 'get', root, 'contrast' }) == '1')
	assert(run_items({ 'set', root, cfg_path, 'floating', '0' }).ok)
	assert(out_of({ 'get', root, 'floating' }) == '0')
	assert(run_items({ 'set', root, cfg_path, 'floating', '1' }).ok)
	assert(out_of({ 'get', root, 'floating' }) == '1')
	assert(run_items({ 'set', root, cfg_path, 'location', 'bottom' }).ok)
	assert(out_of({ 'get', root, 'location' }) == 'bottom')
	strip('0')
	assert(run_items({ 'set', root, cfg_path, 'location', 'top' }).ok)
	assert(out_of({ 'get', root, 'location' }) == 'top')
	assert(run_items({
		'set', root, cfg_path,
		'size', '40', 'blur', '5', 'contrast', '0.5', '0.7', '1.5', 'floating', '0',
	}).ok)
	assert(out_of({ 'get', root, 'size' }) == '40')
	assert(out_of({ 'get', root, 'blur' }) == '5')
	assert(out_of({ 'get', root, 'contrast' }) == '0.5 0.7 1.5')
	assert(out_of({ 'get', root, 'floating' }) == '0')
	assert(run_items({ 'set', root, cfg_path, 'size', '40', 'blur' }).code == 2)

	for _, invalid in ipairs({
		'null', '{', '{"blurStrength":-1}', '{"blurStrength":16}',
		'{"location":"left"}', '{"opacityMode":"bogus"}', '{"contrast":11}',
	}) do
		proc.write_file(cfg_path, invalid .. '\n')
		local r = run_items({ 'server-settings', root })
		assert(r.code == 1 and r.out == '', 'FAIL: invalid server settings accepted: ' .. invalid)
	end
end)

cleanup()
if not ok then
	io.stderr:write(tostring(err), '\n')
	os.exit(1)
end
print('PASS: shared configuration paths, size editing and combined settings; invalid snapshots emit no commands')
