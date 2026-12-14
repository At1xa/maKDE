#!/usr/bin/env luajit
local dir = arg[0]:match('^(.*)/') or '.'
local R = dofile(dir .. '/research.lua')
local proc = dofile(dir .. '/proc.lua')
local tools = dofile(dir .. '/research-tools.lua')
local localdir = R.localdir
local scripts = os.getenv('MAK4_GHIDRA_SCRIPTS') or ((os.getenv('HOME') or '') .. '/ghidra_scripts')
local repo_scripts = R.root .. '/scripts'
local dsc_path = '/System/Volumes/Preboot/Cryptexes/OS/System/Library/dyld/dyld_shared_cache_arm64e'
local index_order = {'WindowServer', 'WindowManager', 'Dock', 'ControlCenter', 'SkyLight', 'QuartzCore', 'HIToolbox', 'AppKit'}
local images = {
	SkyLight = '/System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/SkyLight',
	AppKit = '/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit',
	HIToolbox = '/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox',
	QuartzCore = '/System/Library/Frameworks/QuartzCore.framework/Versions/A/QuartzCore',
}
local standalone = {
	ControlCenter = '/System/Library/CoreServices/ControlCenter.app/Contents/MacOS/ControlCenter',
	Dock = '/System/Library/CoreServices/Dock.app/Contents/MacOS/Dock',
	WindowManager = '/System/Library/CoreServices/WindowManager.app/Contents/MacOS/WindowManager',
	WindowServer = '/System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/Resources/WindowServer',
}
local ghidra, java, ipsw
local function toolchain()
	if not ghidra then
		ghidra = tools.locate(localdir, 'ghidra')
		java = tools.locate(localdir, 'java') .. '/Contents/Home/bin/java'
		ipsw = tools.locate(localdir, 'ipsw') .. '/ipsw'
	end
end
local project = localdir .. '/projects'
local function keys(t) local out = {}; for key in pairs(t) do out[#out + 1] = key end; table.sort(out); return out end
local function os_build()
	local build = R.trim(R.capture({'sw_vers', '-buildVersion'}))
	assert(build ~= '', 'cannot determine macOS build version')
	return build
end
local function script_path()
	local out = {}
	if proc.is_dir(repo_scripts) then out[#out + 1] = repo_scripts end
	if scripts ~= repo_scripts and proc.is_dir(scripts) then out[#out + 1] = scripts end
	assert(#out > 0, 'Missing Ghidra scripts directory: ' .. repo_scripts .. ' / ' .. scripts)
	return table.concat(out, ';')
end
local function require_script(name)
	assert(R.exists(repo_scripts .. '/' .. name) or R.exists(scripts .. '/' .. name),
		'Missing Ghidra script ' .. name .. ' in ' .. repo_scripts .. ' or ' .. scripts .. ' (override with MAK4_GHIDRA_SCRIPTS)')
end
local function ipsw_run(args, opts)
	toolchain()
	assert(R.exists(ipsw), 'ipsw is missing; run scripts/reverse.lua setup')
	local ropts = {env = {LC_ALL = 'C'}}
	if opts then for k, v in pairs(opts) do ropts[k] = v end end
	if ropts.inherit == nil and ropts.capture == nil and ropts.capture_out == nil then
		ropts.inherit = true
	end
	local cmd = {ipsw}
	for _, a in ipairs(args) do cmd[#cmd + 1] = tostring(a) end
	return proc.run(cmd, ropts)
end
local function demangle_swift_map(lines)
	local uniq, seen = {}, {}
	for _, line in ipairs(lines) do
		for tok in line:gmatch('_?%$s[A-Za-z0-9_$.]+') do
			if not seen[tok] then
				seen[tok] = true
				uniq[#uniq + 1] = tok
			end
		end
	end
	if #uniq == 0 then return {} end
	local res = proc.run({'/usr/bin/xcrun', 'swift-demangle', '--compact'}, {
		stdin = table.concat(uniq, '\n') .. '\n',
		capture = true,
	})
	if not res.ok then return {} end
	local map, i = {}, 1
	for d in res.out:gmatch('[^\n]+') do
		if uniq[i] and d ~= uniq[i] then map[uniq[i]] = d end
		i = i + 1
	end
	return map
end
local function annotate_swift_lines(lines)
	local map = demangle_swift_map(lines)
	local out = {}
	for _, line in ipairs(lines) do
		local notes = {}
		for tok in line:gmatch('_?%$s[A-Za-z0-9_$.]+') do
			local d = map[tok]
			if d and not line:find(d, 1, true) then notes[#notes + 1] = d end
		end
		if #notes > 0 then
			out[#out + 1] = line .. '  ; ' .. table.concat(notes, ' | ')
		else
			out[#out + 1] = line
		end
	end
	return out
end
local swift_demangler_cache
local function swift_demangler()
	if swift_demangler_cache == nil then
		local r = proc.run({'/usr/bin/xcrun', '--find', 'swift-demangle'}, {capture = true, capture_err = true})
		local p = r.ok and R.trim(r.out) or ''
		swift_demangler_cache = (p ~= '' and R.exists(p)) and p or false
	end
	return swift_demangler_cache or nil
end
local function headless(argv, log, memory)
	toolchain()
	assert(R.exists(java), 'Java research runtime is missing; run scripts/reverse.lua setup')
	local command = R.args(java, '-Djava.system.class.loader=ghidra.GhidraClassLoader',
		'-Djava.awt.headless=true', '-Dfile.encoding=UTF8', '--enable-native-access=ALL-UNNAMED',
		'-XX:ParallelGCThreads=2', '-XX:CICompilerCount=2', '-Xmx' .. (memory or '4G'),
		'-cp', ghidra .. '/Ghidra/Framework/Utility/lib/Utility.jar',
		'ghidra.Ghidra', 'ghidra.app.util.headless.AnalyzeHeadless', argv)
	R.mkdir(R.dirname(log)); print('Ghidra log: ' .. log); io.flush()
	local env
	local demangler = swift_demangler()
	if demangler then env = {GHIDRA_SWIFT_DEMANGLER = demangler} end
	local r = proc.run(command, {cwd = R.root, out = log, merge_err = true, env = env})
	local text = R.read(log)
	assert(not text:find('REPORT: Analysis timed out', 1, true), 'Ghidra analysis timed out; saved imports may be used for selective exports: ' .. log)
	assert(r.code == 0 and not text:find('ERROR ', 1, true) and not text:find('DECOMPILATION FAILED:', 1, true), 'Ghidra failed; inspect ' .. log)
end
local function setup()
	tools.ensure(localdir, 'java')
	tools.ensure(localdir, 'ghidra')
	tools.patch_swift_cspec(localdir)
	tools.ensure(localdir, 'ipsw')
	tools.ensure(localdir, 'reva')
	tools.install_reva(localdir)
end
local function extract()
	local cache = dsc_path
	assert(R.exists(cache), 'This workflow currently expects an arm64e macOS dyld cache')
	local output = localdir .. '/binaries'
	R.mkdir(project); R.mkdir(output)
	toolchain()
	local paths = {}; for _, name in ipairs(keys(images)) do paths[#paths + 1] = images[name] end
	if R.exists(ipsw) then
		for _, name in ipairs(keys(images)) do
			local binary = output .. '/' .. name
			if R.exists(binary) then R.run({'/bin/rm', '-f', binary}) end
			local r = ipsw_run({'dyld', 'extract', cache, images[name], '-o', output}, {inherit = true})
			assert(r.ok, 'ipsw dyld extract failed for ' .. name .. ' (code ' .. r.code .. ')')
		end
	else
		local marker = R.root .. '/build/menubar-titles.dylib'
		if not R.exists(marker) then R.run({'make', 'build/menubar-titles.dylib'}, {cwd = R.root}) end
		local operation = R.exists(project .. '/cache-export.gpr') and {'-process', marker:match('[^/]+$')} or {'-import', marker}
		require_script('ExportDyld.java')
		headless(R.args(project, 'cache-export', operation, '-noanalysis', '-scriptPath', script_path(),
			'-preScript', 'ExportDyld.java', cache, output, paths), localdir .. '/extract.log', '8G')
	end
	local manifest = {os = R.capture({'sw_vers'}), cache = cache, images = {}}
	for _, name in ipairs(keys(images)) do
		local path = images[name]
		local binary = output .. '/' .. name
		assert(R.exists(binary) and #R.read(binary) > 0, 'Missing extracted image: ' .. name)
		manifest.images[name] = {source = path, sha256 = R.hash(binary)}
	end
	for _, name in ipairs(keys(standalone)) do
		local path = standalone[name]
		if R.exists(path) then
			local dst = output .. '/' .. name
			local _, code = R.run({'xcrun', 'lipo', '-thin', 'arm64e', path, '-output', dst},
				{err = '/dev/null', check = false})
			if code ~= 0 or not R.exists(dst) then
				R.write(dst, R.read(path))
			end
			manifest.images[name] = {source = path, sha256 = R.hash(dst)}
		end
	end
	R.json(output .. '/manifest.json', manifest)
end
local function matching(target)
	local digest = R.hash(localdir .. '/binaries/' .. target)
	for _, suffix in ipairs({'.ready', '.imported'}) do
		local record = project .. '/' .. target .. suffix
		if R.exists(record) and R.trim(R.read(record)) == digest then return true, digest end
	end
	return false, digest
end
local function analyze(target, needles, seconds, export)
	local binary, ready = localdir .. '/binaries/' .. target, project .. '/' .. target .. '.ready'
	assert(R.exists(binary), 'Run reverse extract first'); R.mkdir(project)
	local resumable, digest = matching(target)
	local imported = R.exists(ready) and R.trim(R.read(ready)) == digest
	if export then assert(resumable, 'No imported project for this binary; run analyze first'); imported = true end
	local operation = imported and {'-process', target, '-noanalysis', '-readOnly'} or resumable and {'-process', target}
		or {'-import', binary, '-loader', 'MachoLoader', '-processor', 'AARCH64:LE:64:AppleSilicon', '-cspec', 'default', '-overwrite'}
	local output, log = localdir .. '/decompiled', localdir .. '/' .. target .. '-analysis.log'
	if not imported and not resumable and R.exists(output .. '/' .. target) then R.run({'/bin/rm', '-rf', output .. '/' .. target}) end
	require_script('DecompileSelected.java')
	local ok, err = pcall(headless, R.args(project, target, operation, '-max-cpu', '2', '-analysisTimeoutPerFile', seconds,
		'-scriptPath', script_path(), '-postScript', 'DecompileSelected.java', output, needles), log)
	if R.exists(log) and R.read(log):find('Save succeeded for:', 1, true) then R.write(project .. '/' .. target .. '.imported', digest .. '\n') end
	if not ok then error(err, 0) end
	local index = output .. '/' .. target .. '/functions.tsv'
	assert(R.exists(index) and R.trim(R.read(index)) ~= '', 'No matching functions; inspect project symbols before using different queries')
	assert(R.read(log):find('DECOMPILED ', 1, true), 'No functions match this query; existing exports were preserved')
	for line in R.read(index):gmatch('[^\n]+') do assert(line:match('\ttrue$'), 'Some selected functions failed to decompile; inspect ' .. index) end
	if not export then R.write(ready, digest .. '\n') end
	io.write(R.read(index))
end
local function symbols(target, needles)
	assert(matching(target), 'No matching imported project; run analyze first')
	local output = localdir .. '/' .. target .. '-symbols.tsv'
	require_script('ListSymbols.java')
	headless(R.args(project, target, '-process', target, '-noanalysis', '-readOnly',
		'-scriptPath', script_path(), '-postScript', 'ListSymbols.java', output, needles), localdir .. '/' .. target .. '-symbols.log')
	assert(R.exists(output) and R.trim(R.read(output)) ~= '', 'No matching symbols; inspect the project manually'); print(output)
end
local function labelRunning(target, needles, pid)
	assert(pid and pid > 0, 'Control Center runtime labeling needs an explicit --pid PID')
	local expected = R.image_uuid(localdir .. '/binaries/' .. target)
	assert(matching(target), 'Import this binary before applying live runtime labels')
	local sources = {}
	for _, name in ipairs({'scripts/runtime-labels.c', 'scripts/runtime-labeler.c',
		'src/inject/main.c', 'src/inject/bootstrap.S', 'src/inject/api.h', 'src/inject/entitlements.plist',
		'src/inject/reclaim.c'}) do sources[#sources + 1] = R.root .. '/' .. name end
	local content = {}; for _, path in ipairs(sources) do content[#content + 1] = R.read(path) end
	local version, directory = R.sha256(table.concat(content)):sub(1, 16), localdir .. '/tools'
	R.mkdir(directory)
	local library, controller = directory .. '/runtime-labels-' .. version .. '.dylib', directory .. '/runtime-labeler-' .. version
	local flags = {'clang', '-arch', 'arm64e', '-std=c99', '-O2', '-Wall', '-Wextra'}
	if not R.exists(library) then R.run(R.args(flags, '-dynamiclib', sources[1], '-lobjc', '-o', library)) end
	if not R.exists(controller) then
		R.run(R.args({'clang', '-arch', 'arm64e', '-std=c99', '-O2', '-Wall', '-Wextra', '-DMAK4_INJECT_LIBRARY', '-c', sources[3], '-o', directory .. '/inject-main.o'}))
		R.run(R.args({'clang', '-arch', 'arm64e', '-std=c99', '-O2', '-Wall', '-Wextra', '-c', sources[7], '-o', directory .. '/inject-reclaim.o'}))
		R.run(R.args(flags, {sources[2], directory .. '/inject-main.o', directory .. '/inject-reclaim.o', sources[4]}, '-o', controller))
		R.run({'codesign', '--force', '--sign', '-', '--entitlements', sources[6], controller})
	end
	local records, seen = {}, {}
	for _, needle in ipairs(needles) do
		local out, code = R.capture({controller, tostring(pid), library, needle, target}, {check = false, timeout = 30})
		assert(code == 0 and out:sub(1, 5) == 'PASS:', out)
		assert(out:find('# ' .. target .. ' UUID ' .. expected, 1, true), 'Running image differs from extracted binary; refusing live labels')
		local first = true
		for line in out:gmatch('[^\n]+') do if not first and not seen[line] then records[#records + 1] = line; seen[line] = true end; first = false end
	end
	local output = localdir .. '/' .. target .. '-runtime-methods.tsv'
	R.write(output, table.concat(records, '\n') .. '\n')
	require_script('ImportObjC.java'); require_script('DecompileSelected.java')
	headless(R.args(project, target, '-process', target, '-noanalysis', '-max-cpu', '2', '-scriptPath', script_path(),
		'-preScript', 'ImportObjC.java', output, '-postScript', 'DecompileSelected.java', localdir .. '/decompiled', needles),
		localdir .. '/' .. target .. '-labels.log')
	print('Validated live runtime labels saved: ' .. output)
end
local function label(target, needles, pid, classes)
	if target == 'ControlCenter' then labelRunning(target, #needles > 0 and needles or {'ControlCenterApp.StatusItem'}, pid); return end
	assert(target == 'AppKit', 'Runtime Objective-C labels currently target AppKit and ControlCenter')
	R.run({'make', 'build/objc-inspect'}, {cwd = R.root})
	local output = localdir .. '/AppKit-runtime-methods.tsv'
	R.run(R.args(R.root .. '/build/objc-inspect', 'symbols', output, {'MenuBar', 'StatusBar', 'StatusItem', 'MenuImpl', 'MenuTracking', 'NSMenu', 'AppleMenu'}, classes), {cwd = R.root})
	assert(R.read(output):find('# AppKit UUID ' .. R.image_uuid(localdir .. '/binaries/AppKit'), 1, true), 'Runtime AppKit differs from extracted AppKit; extract this OS build first')
	require_script('ImportObjC.java'); require_script('DecompileSelected.java')
	headless(R.args(project, target, '-process', target, '-noanalysis', '-max-cpu', '2', '-scriptPath', script_path(),
		'-preScript', 'ImportObjC.java', output, '-postScript', 'DecompileSelected.java', localdir .. '/decompiled',
		#needles > 0 and needles or {'NSMenuTrackingSession', 'MenuBarImpl', 'StatusItem', 'StatusBarButton'}), localdir .. '/AppKit-labels.log')
	print('Runtime method encodings and labeled decompilation saved under ' .. localdir)
end
local function ui()
	toolchain()
	assert(R.exists(java), 'Java research runtime is missing; run scripts/reverse.lua setup')
	local flags = {}
	for line in R.read(ghidra .. '/support/launch.properties'):gmatch('[^\n]+') do
		local value = line:match('^VMARGS=(.*)') or line:match('^VMARGS_MACOS=(.*)')
		if value then for _, flag in ipairs(R.words(value)) do flags[#flags + 1] = flag end end
	end
	local found = false; for _, flag in ipairs(flags) do if flag == '--enable-native-access=ALL-UNNAMED' then found = true end end
	if not found then flags[#flags + 1] = '--enable-native-access=ALL-UNNAMED' end
	R.mkdir(localdir)
	local log = localdir .. '/Ghidra-ui.log'
	local child = R.spawn(R.args('/usr/bin/nohup', java, flags, '-Xdock:name=Ghidra', '-Xmx4G',
		'-cp', ghidra .. '/Ghidra/Framework/Utility/lib/Utility.jar', 'ghidra.Ghidra', 'ghidra.GhidraRun'),
		{out = log, err = log, append = true, group = true})
	print('Ghidra GUI PID ' .. child.pid .. '; log: ' .. log)
end
local function mcp(argv)
	toolchain()
	assert(R.exists(java), 'Java research runtime is missing; run scripts/reverse.lua setup')
	tools.install_reva(localdir)
	local name, port, scripting, i = nil, 8765, false, 1
	while i <= #argv do
		local value = argv[i]
		if value == '--port' then
			i = i + 1
			local n = tonumber(argv[i])
			assert(n and n % 1 == 0 and n >= 1024 and n <= 65535, '--port requires an integer 1024..65535')
			port = n
		elseif value == '--allow-scripting' then
			scripting = true
		elseif value:sub(1, 2) == '--' then
			error('unknown option: ' .. value, 0)
		else
			assert(not name, 'mcp accepts at most one project name')
			name = value
		end
		i = i + 1
	end
	name = name or ('mak4_' .. os_build())
	R.mkdir(project)
	local props = localdir .. '/reva.properties'
	R.write(props, table.concat({
		'reva.server.options.server.host=127.0.0.1',
		'reva.server.options.server.port=' .. tostring(port),
		'reva.server.options.server.enabled=true',
		'reva.server.options.api.key.authentication.enabled=false',
		'reva.server.options.decompiler.timeout.seconds=30',
	}, '\n') .. '\n')
	local demangler = swift_demangler()
	if demangler then R.setenv('GHIDRA_SWIFT_DEMANGLER', demangler) end
	local disabled = scripting and '' or 'scripting'
	R.exec(R.args(java, '-Djava.system.class.loader=ghidra.GhidraClassLoader',
		'-Djava.awt.headless=true', '-Dfile.encoding=UTF8', '--enable-native-access=ALL-UNNAMED',
		'-XX:ParallelGCThreads=2', '-XX:CICompilerCount=2', '-Xmx4G',
		'-cp', ghidra .. '/Ghidra/Framework/Utility/lib/Utility.jar',
		'ghidra.Ghidra', 'RevaHeadlessMain', props, project, name, disabled))
end
local function project_has_target(proj_name, target)
	for _, sub in ipairs({'idata', 'versioned'}) do
		local idx = project .. '/' .. proj_name .. '.rep/' .. sub .. '/~index.dat'
		if R.exists(idx) then
			for line in R.read(idx):gmatch('[^\n]+') do
				if line:match('^%s*%x+:([^:]+):%x+%s*$') == target then return true end
			end
		end
	end
	return false
end
local function index(targets, seconds, overwrite)
	local list = #targets > 0 and targets or index_order
	for _, target in ipairs(list) do
		assert(images[target] or standalone[target], 'unknown target: ' .. target)
	end
	require_script('DisableSlowAnalyzers.java')
	require_script('ApplySwiftABI.java')
	R.mkdir(project)
	local proj_name = 'mak4_' .. os_build()
	for _, target in ipairs(list) do
		if not overwrite and project_has_target(proj_name, target) then
			print('Skipping ' .. target .. ' (already imported in ' .. proj_name .. '; pass --overwrite to re-index)')
		else
			local binary = localdir .. '/binaries/' .. target
			assert(R.exists(binary), 'Run reverse extract first: ' .. binary)
			local op = {'-import', binary, '-loader', 'MachoLoader', '-loader-reexport', 'false', '-processor', 'AARCH64:LE:64:AppleSilicon', '-cspec', 'default'}
			if overwrite then
				op[#op + 1] = '-overwrite'
				op[#op + 1] = '-commit'
				op[#op + 1] = 're-index'
			end
			local log = localdir .. '/' .. target .. '-index.log'
			headless(R.args(project, proj_name, op, '-max-cpu', '4', '-analysisTimeoutPerFile', seconds,
				'-scriptPath', script_path(), '-preScript', 'DisableSlowAnalyzers.java',
				'-postScript', 'ApplySwiftABI.java'), log)
			print('Indexed ' .. target .. ' into ' .. proj_name)
		end
	end
end
local function sym(symbol, image)
	assert(symbol and symbol ~= '', 'usage: reverse sym <SYMBOL_OR_SELECTOR> [IMAGE]')
	assert(R.exists(dsc_path), 'Missing dyld shared cache: ' .. dsc_path)
	local argv = {'dyld', 'symaddr', dsc_path}
	if image and image ~= '' then
		argv[#argv + 1] = '--image'
		argv[#argv + 1] = images[image] or image
	end
	argv[#argv + 1] = '--'
	argv[#argv + 1] = symbol
	local r = ipsw_run(argv, {capture = true, capture_err = true})
	if r.err ~= '' then io.stderr:write(r.err) end
	assert(r.ok, 'ipsw dyld symaddr failed (' .. r.code .. ')')
	local lines = {}
	for line in r.out:gmatch('[^\n]+') do lines[#lines + 1] = line end
	for _, line in ipairs(annotate_swift_lines(lines)) do print(line) end
end
local function analyze_disass_abi(lines)
	local x20_written, x20_self = false, false
	local floats, float_seen = {}, {}
	for _, line in ipairs(lines) do
		local mnem, raw_ops = line:match('^0x%x+:%s+[%x%s]+%s+(%S+)%s*(.*)$')
		if mnem then
			mnem = mnem:lower()
			local ops = raw_ops:gsub('%s*;.*$', ''):gsub('%s*//.*$', '')
			for reg in ops:gmatch('%f[%w]([dqv][0-3])%f[^%w]') do
				if not float_seen[reg] then
					float_seen[reg] = true
					floats[#floats + 1] = reg
				end
			end
			local is_store = (mnem == 'str' or mnem == 'stur' or mnem == 'stp')
			local is_no_dst = (mnem == 'cmp' or mnem == 'cmn' or mnem == 'tst'
				or mnem == 'cbz' or mnem == 'cbnz' or mnem == 'tbz' or mnem == 'tbnz'
				or mnem == 'br' or mnem == 'blr' or mnem == 'ret' or mnem == 'retab' or mnem == 'retaa')
			if is_store then
				local addr = ops:match('%[(.-)%]') or ''
				local base_sp = addr:find('%f[%w]sp%f[^%w]') or addr:find('%f[%w]fp%f[^%w]') or addr:find('%f[%w]x29%f[^%w]')
				local addr_x20 = addr:find('%f[%w][xw]20%f[^%w]')
				local src_x20 = ops:find('%f[%w][xw]20%f[^%w]')
				if src_x20 and not (base_sp and not addr_x20) and not x20_written then
					x20_self = true
				end
			elseif is_no_dst then
				if ops:find('%f[%w][xw]20%f[^%w]') and not x20_written then
					x20_self = true
				end
			else
				local dst, rest = ops:match('^([^,]+),(.*)$')
				if not dst then dst, rest = ops, '' end
				if rest:find('%f[%w][xw]20%f[^%w]') and not x20_written then
					x20_self = true
				end
				if dst:find('%f[%w][xw]20%f[^%w]') then
					x20_written = true
				end
			end
		end
	end
	if not x20_self and #floats == 0 then return nil end
	local parts = {}
	if x20_self then parts[#parts + 1] = 'reads x20 before write (swiftself)' end
	if #floats > 0 then parts[#parts + 1] = 'uses ' .. table.concat(floats, ', ') end
	return '[abi] ' .. table.concat(parts, '; ')
end
local function disass(target, expr, use_cache)
	assert(target and expr, 'usage: reverse disass <TARGET> <VADDR_OR_SYMBOL> [--cache]')
	local is_dsc = images[target] ~= nil
	assert(is_dsc or standalone[target], 'unknown target: ' .. target)
	local argv
	if is_dsc then
		assert(R.exists(dsc_path), 'Missing dyld shared cache: ' .. dsc_path)
		argv = {'dyld', 'disass', dsc_path}
		if expr:match('^0[xX]%x+$') then
			argv[#argv + 1] = '--vaddr'; argv[#argv + 1] = expr
		else
			argv[#argv + 1] = '--symbol-image'; argv[#argv + 1] = images[target]
			argv[#argv + 1] = '--symbol'; argv[#argv + 1] = expr
		end
	else
		local binary = localdir .. '/binaries/' .. target
		assert(R.exists(binary), 'Run reverse extract first: ' .. binary)
		argv = {'macho', 'disass', binary}
		if expr:match('^0[xX]%x+$') then
			argv[#argv + 1] = '--vaddr'; argv[#argv + 1] = expr
		else
			argv[#argv + 1] = '--symbol'; argv[#argv + 1] = expr
		end
	end
	if use_cache then
		local cache_dir = localdir .. '/cache'
		R.mkdir(cache_dir)
		argv[#argv + 1] = '--cache'
		argv[#argv + 1] = cache_dir .. '/' .. (is_dsc and 'dsc.a2s' or (target .. '.a2s'))
	else
		argv[#argv + 1] = '-q'
	end
	argv[#argv + 1] = '--demangle'
	local r = ipsw_run(argv, {capture = true, capture_err = true})
	if r.err ~= '' then io.stderr:write(r.err) end
	assert(r.ok, 'ipsw disass failed (' .. r.code .. ')')
	local lines = {}
	for line in r.out:gmatch('[^\n]+') do lines[#lines + 1] = line end
	local abi = analyze_disass_abi(lines)
	if abi then print(abi) end
	for _, line in ipairs(annotate_swift_lines(lines)) do print(line) end
end
local function objc_dump(target, class_name)
	assert(target, 'usage: reverse objc <TARGET> [CLASS]')
	if images[target] then
		assert(R.exists(dsc_path), 'Missing dyld shared cache: ' .. dsc_path)
		local argv = {'class-dump', dsc_path, images[target], '--demangle'}
		if class_name and class_name ~= '' then
			argv[#argv + 1] = '--class'; argv[#argv + 1] = class_name
		end
		local r = ipsw_run(argv, {inherit = true})
		os.exit(r.code)
	else
		assert(standalone[target], 'unknown target: ' .. target)
		local binary = localdir .. '/binaries/' .. target
		assert(R.exists(binary), 'Run reverse extract first: ' .. binary)
		if class_name and class_name ~= '' then
			local r = ipsw_run({'class-dump', binary, '--class', class_name, '--demangle'}, {inherit = true})
			os.exit(r.code)
		end
		local r = ipsw_run({'macho', 'info', '-o', binary}, {inherit = true})
		os.exit(r.code)
	end
end
local usage = table.concat({
	'usage:',
	'  reverse setup|extract|ui',
	'  reverse index [TARGET ...] [--analysis-seconds N] [--overwrite]',
	'  reverse mcp [PROJECT] [--port N] [--allow-scripting]',
	'  reverse sym <SYMBOL_OR_SELECTOR> [IMAGE]',
	'  reverse disass <TARGET> <VADDR_OR_SYMBOL> [--cache]',
	'  reverse objc <TARGET> [CLASS]',
	'  reverse ipsw [ARG ...]',
	'  reverse analyze|decompile|symbols|label TARGET [ARGUMENT ...] [--analysis-seconds N] [--pid PID] [--classes CLASS ...]',
}, '\n')
R.main(function()
	if arg[1] == '--help' or arg[1] == '-h' or not arg[1] then print(usage); return end
	if arg[1] == 'ipsw' then
		local pass = {}
		for i = 2, #arg do pass[#pass + 1] = arg[i] end
		local r = ipsw_run(pass, {inherit = true})
		os.exit(r.code)
	end
	if arg[1] == 'mcp' then
		local pass = {}
		for i = 2, #arg do pass[#pass + 1] = arg[i] end
		mcp(pass)
		return
	end
	if arg[1] == 'sym' then
		assert(#arg >= 2 and #arg <= 3, 'usage: reverse sym <SYMBOL_OR_SELECTOR> [IMAGE]')
		sym(arg[2], arg[3])
		return
	end
	if arg[1] == 'disass' then
		local target, expr, use_cache
		for i = 2, #arg do
			local value = arg[i]
			if value == '--cache' then use_cache = true
			elseif value:sub(1, 2) == '--' then error('unknown option: ' .. value, 0)
			elseif not target then target = value
			elseif not expr then expr = value
			else error('unexpected argument: ' .. value, 0) end
		end
		disass(target, expr, use_cache)
		return
	end
	if arg[1] == 'objc' then
		assert(#arg >= 2 and #arg <= 3, 'usage: reverse objc <TARGET> [CLASS]')
		objc_dump(arg[2], arg[3])
		return
	end
	if arg[1] == 'index' then
		local targets, seconds, overwrite, i = {}, 180, false, 2
		while i <= #arg do
			local value = arg[i]
			if value == '--analysis-seconds' then
				i = i + 1
				local n = tonumber(arg[i])
				assert(n and n % 1 == 0 and n > 0, '--analysis-seconds requires a positive integer')
				seconds = n
			elseif value == '--overwrite' then
				overwrite = true
			elseif value:sub(1, 2) == '--' then
				error('unknown option: ' .. value, 0)
			else
				targets[#targets + 1] = value
			end
			i = i + 1
		end
		index(targets, seconds, overwrite)
		return
	end
	local command, target, needles, classes, seconds, pid = arg[1], nil, {}, {}, 300, nil
	local valid = {setup = true, extract = true, ui = true, analyze = true, decompile = true, symbols = true, label = true}
	assert(valid[command], usage)
	local i = 2
	while i <= #arg do
		local value = arg[i]
		if value == '--analysis-seconds' or value == '--pid' then
			i = i + 1; local n = tonumber(arg[i]); assert(n and n % 1 == 0, value .. ' requires an integer')
			if value == '--pid' then pid = n else seconds = n end
		elseif value == '--classes' then
			while arg[i + 1] and arg[i + 1]:sub(1, 2) ~= '--' do i = i + 1; classes[#classes + 1] = arg[i] end
		elseif value:sub(1, 2) == '--' then error('unknown option: ' .. value, 0)
		elseif not target then target = value
		else needles[#needles + 1] = value end
		i = i + 1
	end
	if target then assert(images[target] or standalone[target], 'unknown target: ' .. target) end
	if command == 'setup' then setup()
	elseif command == 'extract' then extract()
	elseif command == 'ui' then ui()
	else
		assert(target, 'target required')
		if command == 'analyze' or command == 'decompile' then
			assert(seconds > 0, 'analysis-seconds must be positive')
			analyze(target, #needles > 0 and needles or {'MenuBar'}, seconds, command == 'decompile')
		elseif command == 'symbols' then symbols(target, #needles > 0 and needles or {'Menu', 'Status'})
		elseif command == 'label' then label(target, needles, pid, classes) end
	end
end)
