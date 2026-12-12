#!/usr/bin/env luajit
local dir = arg[0]:match('^(.*)/') or '.'
local R = dofile(dir .. '/research.lua')
local proc = dofile(dir .. '/proc.lua')
local tools = dofile(dir .. '/research-tools.lua')
local localdir = R.localdir
local scripts = os.getenv('MKD_GHIDRA_SCRIPTS') or ((os.getenv('HOME') or '') .. '/ghidra_scripts')
local repo_scripts = R.root .. '/scripts'
local dsc_path = '/System/Volumes/Preboot/Cryptexes/OS/System/Library/dyld/dyld_shared_cache_arm64e'
local index_order = {'WindowServer', 'WindowManager', 'Dock', 'ControlCenter', 'MenuBarAgent', 'SkyLight', 'QuartzCore', 'HIToolbox', 'AppKit'}
local images = {
	SkyLight = '/System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/SkyLight',
	AppKit = '/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit',
	HIToolbox = '/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox',
	QuartzCore = '/System/Library/Frameworks/QuartzCore.framework/Versions/A/QuartzCore',
}
local standalone = {
	ControlCenter = '/System/Library/CoreServices/ControlCenter.app/Contents/MacOS/ControlCenter',
	Dock = '/System/Library/CoreServices/Dock.app/Contents/MacOS/Dock',
	MenuBarAgent = '/System/Library/CoreServices/MenuBarAgent.app/Contents/MacOS/MenuBarAgent',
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
		'Missing Ghidra script ' .. name .. ' in ' .. repo_scripts .. ' or ' .. scripts .. ' (override with MKD_GHIDRA_SCRIPTS)')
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
	assert(R.exists(ipsw), 'ipsw is missing; run scripts/reverse.lua setup')
	for _, name in ipairs(keys(images)) do
		local binary = output .. '/' .. name
		if R.exists(binary) then R.run({'/bin/rm', '-f', binary}) end
		local r = ipsw_run({'dyld', 'extract', cache, images[name], '-o', output}, {inherit = true})
		assert(r.ok, 'ipsw dyld extract failed for ' .. name .. ' (code ' .. r.code .. ')')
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
	name = name or ('mkd_' .. os_build())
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
	local proj_name = 'mkd_' .. os_build()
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
local function resolve_target(target)
	if images[target] then return 'dsc', images[target] end
	if standalone[target] then
		local extracted = localdir .. '/binaries/' .. target
		if R.exists(extracted) then return 'macho', extracted end
		if R.exists(standalone[target]) then return 'macho', standalone[target] end
		error('Run reverse extract first: ' .. extracted, 0)
	end
	if R.exists(target) then return 'macho', target end
	if target:sub(1, 1) == '/' then return 'dsc', target end
	local priv = '/System/Library/PrivateFrameworks/' .. target .. '.framework/Versions/A/' .. target
	local pub = '/System/Library/Frameworks/' .. target .. '.framework/Versions/A/' .. target
	if R.exists(priv) then return 'macho', priv end
	if R.exists(pub) then return 'macho', pub end
	return 'dsc', target
end
local function resolve_dlopen(target)
	if images[target] then return images[target] end
	if standalone[target] then return standalone[target] end
	if target:sub(1, 1) == '/' then return target end
	if R.exists(target) then return R.absolute(target) end
	local priv = '/System/Library/PrivateFrameworks/' .. target .. '.framework/Versions/A/' .. target
	local pub = '/System/Library/Frameworks/' .. target .. '.framework/Versions/A/' .. target
	if R.exists('/System/Library/PrivateFrameworks/' .. target .. '.framework') then return priv end
	if R.exists('/System/Library/Frameworks/' .. target .. '.framework') then return pub end
	return priv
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
		if not mnem then
			mnem, raw_ops = line:match('^%s*0x%x+%s+<[^>]+>:%s+(%S+)%s*(.*)$')
		end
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
local function disass_one(target, expr, use_cache)
	local kind, resolved = resolve_target(target)
	local is_dsc = (kind == 'dsc')
	local argv
	if is_dsc then
		assert(R.exists(dsc_path), 'Missing dyld shared cache: ' .. dsc_path)
		argv = {'dyld', 'disass', dsc_path}
		if expr:match('^0[xX]%x+$') then
			argv[#argv + 1] = '--vaddr'; argv[#argv + 1] = expr
		else
			argv[#argv + 1] = '--symbol-image'; argv[#argv + 1] = resolved
			argv[#argv + 1] = '--symbol'; argv[#argv + 1] = expr
		end
	else
		argv = {'macho', 'disass', resolved}
		if expr:match('^0[xX]%x+$') then
			argv[#argv + 1] = '--vaddr'; argv[#argv + 1] = expr
		else
			argv[#argv + 1] = '--symbol'; argv[#argv + 1] = expr
		end
	end
	if use_cache then
		local cache_dir = localdir .. '/cache'
		R.mkdir(cache_dir)
		local cname = target:gsub('[^%w%._%-]', '_')
		argv[#argv + 1] = '--cache'
		argv[#argv + 1] = cache_dir .. '/' .. (is_dsc and 'dsc.a2s' or (cname .. '.a2s'))
	else
		argv[#argv + 1] = '-q'
	end
	argv[#argv + 1] = '--demangle'
	local r = ipsw_run(argv, {capture = true, capture_err = true})
	if r.err ~= '' then io.stderr:write(r.err) end
	assert(r.ok, 'ipsw disass failed (' .. r.code .. ') for ' .. expr)
	local lines = {}
	for line in r.out:gmatch('[^\n]+') do lines[#lines + 1] = line end
	local abi = analyze_disass_abi(lines)
	if abi then print(abi) end
	for _, line in ipairs(annotate_swift_lines(lines)) do print(line) end
end
local function disass(target, exprs, use_cache)
	assert(target and #exprs > 0, 'usage: reverse disass <TARGET> <VADDR_OR_SYMBOL> [...] [--cache]')
	for idx, expr in ipairs(exprs) do
		if #exprs > 1 then print('=== ' .. expr .. ' ===') end
		disass_one(target, expr, use_cache)
	end
end
local function objc_dump(target, class_name)
	assert(target, 'usage: reverse objc <TARGET> [CLASS]')
	local kind, resolved = resolve_target(target)
	if kind == 'dsc' then
		assert(R.exists(dsc_path), 'Missing dyld shared cache: ' .. dsc_path)
		local argv = {'class-dump', dsc_path, resolved, '--demangle'}
		if class_name and class_name ~= '' then
			argv[#argv + 1] = '--class'; argv[#argv + 1] = class_name
		end
		local r = ipsw_run(argv, {inherit = true})
		os.exit(r.code)
	else
		if class_name and class_name ~= '' then
			local r = ipsw_run({'class-dump', resolved, '--class', class_name, '--demangle'}, {inherit = true})
			os.exit(r.code)
		end
		local r = ipsw_run({'macho', 'info', '-o', resolved}, {inherit = true})
		os.exit(r.code)
	end
end
local function lldb_quote(s)
	return '"' .. s:gsub('\\', '\\\\'):gsub('"', '\\"') .. '"'
end
local function find_lldb_host(explicit)
	if explicit then
		assert(R.exists(explicit), 'Missing --bin host binary: ' .. explicit)
		return explicit
	end
	local candidates = {
		R.root .. '/build/panel-items',
		R.root .. '/build/mkd',
		R.root .. '/build/dock-call',
	}
	for _, p in ipairs(candidates) do
		if R.exists(p) then return p end
	end
	error('No debuggable host binary found in build/; run make build or pass --bin PATH', 0)
end
local function lldb_batch(mode, items, dlopens, host_bin, use_cache)
	assert(mode == 'lookup' or mode == 'disass' or mode == 'expr',
		'usage: reverse lldb lookup|disass|expr <ITEM> [...] [--dlopen TARGET ...] [--bin PATH] [--no-cache]')
	assert(#items > 0, 'reverse lldb ' .. mode .. ' requires at least one item')
	local build = os_build()
	local resolved_dl = {}
	for _, d in ipairs(dlopens) do resolved_dl[#resolved_dl + 1] = resolve_dlopen(d) end
	local cache_file
	if use_cache and mode ~= 'expr' then
		local key_src = table.concat({build, mode, table.concat(resolved_dl, '\0'), table.concat(items, '\0')}, '\1')
		local key = proc.sha256(key_src)
		local cache_dir = localdir .. '/cache/lldb/' .. build
		R.mkdir(cache_dir)
		cache_file = cache_dir .. '/' .. key .. '.txt'
		if R.exists(cache_file) then
			io.write(R.read(cache_file))
			return
		end
	end
	local bin = find_lldb_host(host_bin)
	local argv = {
		'/usr/bin/xcrun', 'lldb', '--batch', '--no-lldbinit',
		'-o', 'settings set auto-confirm true',
		'-o', 'file ' .. lldb_quote(bin),
		'-o', 'b main',
		'-o', 'run --help',
	}
	for _, path in ipairs(resolved_dl) do
		argv[#argv + 1] = '-o'
		argv[#argv + 1] = 'expr -l objc -- (void *)dlopen(' .. lldb_quote(path) .. ', 2)'
	end
	local cmds = {}
	for _, item in ipairs(items) do
		local cmd
		if mode == 'lookup' then
			cmd = 'image lookup -rn ' .. lldb_quote(item)
		elseif mode == 'disass' then
			if item:match('^0[xX]%x+$') then
				cmd = 'disassemble -a ' .. item
			else
				cmd = 'disassemble -n ' .. lldb_quote(item)
			end
		else
			cmd = 'expr -l objc -- ' .. item
		end
		cmds[#cmds + 1] = {item = item, cmd = cmd}
		argv[#argv + 1] = '-o'
		argv[#argv + 1] = cmd
	end
	argv[#argv + 1] = '-o'
	argv[#argv + 1] = 'kill'
	local r = proc.run(argv, {in_path = '/dev/null', capture = true, capture_err = true, timeout_ms = 60000})
	if not r.ok then
		if r.err ~= '' then io.stderr:write(r.err) end
		error('lldb batch failed (' .. tostring(r.code) .. ')', 0)
	end
	local sections, cur = {}, nil
	local cmd_idx = 0
	for line in (r.out .. '\n'):gmatch('([^\n]*)\n') do
		local prompt_cmd = line:match('^%(lldb%)%s+(.*)$')
		if prompt_cmd then
			local matched = nil
			for j = cmd_idx + 1, #cmds do
				if prompt_cmd == cmds[j].cmd then
					matched = j
					break
				end
			end
			if matched then
				cmd_idx = matched
				cur = {item = cmds[matched].item, lines = {}}
				sections[#sections + 1] = cur
			else
				cur = nil
			end
		elseif cur then
			cur.lines[#cur.lines + 1] = line
		end
	end
	local out = {}
	for _, sec in ipairs(sections) do
		while #sec.lines > 0 and sec.lines[#sec.lines] == '' do
			sec.lines[#sec.lines] = nil
		end
		if #sections > 1 then out[#out + 1] = '=== ' .. sec.item .. ' ===' end
		if mode == 'disass' then
			local abi = analyze_disass_abi(sec.lines)
			if abi then out[#out + 1] = abi end
		end
		for _, line in ipairs(annotate_swift_lines(sec.lines)) do
			out[#out + 1] = line
		end
	end
	local rendered = table.concat(out, '\n') .. (#out > 0 and '\n' or '')
	if r.err ~= '' then
		for line in r.err:gmatch('[^\n]+') do
			if not line:find('unable to resolve breakpoint', 1, true) then
				io.stderr:write(line, '\n')
			end
		end
	end
	if cache_file and #out > 0 then R.write(cache_file, rendered) end
	io.write(rendered)
end
local usage = table.concat({
	'usage:',
	'  reverse setup|extract|ui',
	'  reverse index [TARGET ...] [--analysis-seconds N] [--overwrite]',
	'  reverse mcp [PROJECT] [--port N] [--allow-scripting]',
	'  reverse sym <SYMBOL_OR_SELECTOR> [IMAGE]',
	'  reverse disass <TARGET> <VADDR_OR_SYMBOL> [...] [--cache]',
	'  reverse objc <TARGET> [CLASS]',
	'  reverse lldb lookup|disass|expr <ITEM> [...] [--dlopen TARGET ...] [--bin PATH] [--no-cache]',
	'  reverse ipsw [ARG ...]',
	'  reverse analyze|decompile|symbols TARGET [ARGUMENT ...] [--analysis-seconds N]',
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
		local target, exprs, use_cache = nil, {}, false
		for i = 2, #arg do
			local value = arg[i]
			if value == '--cache' then use_cache = true
			elseif value:sub(1, 2) == '--' then error('unknown option: ' .. value, 0)
			elseif not target then target = value
			else exprs[#exprs + 1] = value end
		end
		disass(target, exprs, use_cache)
		return
	end
	if arg[1] == 'lldb' then
		local mode = arg[2]
		local items, dlopens, host_bin, use_cache, i = {}, {}, nil, true, 3
		while i <= #arg do
			local value = arg[i]
			if value == '--dlopen' then
				i = i + 1
				assert(arg[i] and arg[i] ~= '', '--dlopen requires a target or path')
				dlopens[#dlopens + 1] = arg[i]
			elseif value == '--bin' then
				i = i + 1
				assert(arg[i] and arg[i] ~= '', '--bin requires a path')
				host_bin = arg[i]
			elseif value == '--no-cache' then
				use_cache = false
			elseif value:sub(1, 2) == '--' then
				error('unknown option: ' .. value, 0)
			else
				items[#items + 1] = value
			end
			i = i + 1
		end
		lldb_batch(mode, items, dlopens, host_bin, use_cache)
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
	local command, target, needles, seconds = arg[1], nil, {}, 300
	local valid = {setup = true, extract = true, ui = true, analyze = true, decompile = true, symbols = true}
	assert(valid[command], usage)
	local i = 2
	while i <= #arg do
		local value = arg[i]
		if value == '--analysis-seconds' then
			i = i + 1; local n = tonumber(arg[i]); assert(n and n % 1 == 0, value .. ' requires an integer')
			seconds = n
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
		elseif command == 'symbols' then symbols(target, #needles > 0 and needles or {'Menu', 'Status'}) end
	end
end)
