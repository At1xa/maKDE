#!/usr/bin/env luajit
local R = dofile((arg[0]:match('^(.*)/') or '.') .. '/../scripts/research.lua')
local passed = 0
local function check(ok, message) assert(ok, message); passed = passed + 1; print('PASS: ' .. message) end
local directory = R.trim(R.capture({'/usr/bin/mktemp', '-d', '/private/tmp/mak4-research.XXXXXX'}))
local function path(name) return directory .. '/' .. name end
local function rejects(fn) return not pcall(fn) end
local function u32(n, be)
	local bytes = {}; for _ = 1, 4 do bytes[#bytes + 1] = n % 256; n = math.floor(n / 256) end
	return be and string.char(bytes[4], bytes[3], bytes[2], bytes[1]) or string.char(unpack(bytes))
end
local function thin(uuid)
	return u32(0xfeedfacf) .. u32(0x100000c) .. u32(2) .. u32(6) .. u32(1) .. u32(24) .. u32(0) .. u32(0) .. u32(0x1b) .. u32(24) .. uuid
end
local function uuid(data, name) local file = path(name or 'image'); R.write(file, data); return R.image_uuid(file) end
local function test()
	local sample = [[{"array":[0,-2,1.25e2,false,null,"\uD83D\uDE00"],"empty":[],"object":{}}]]
	local decoded = R.decode(sample)
	check(decoded.array[5] == R.null and decoded.array[6] == '\240\159\152\128' and decoded.array[3] == 125, 'JSON preserves nulls, booleans, numbers and surrogate pairs')
	check(R.encode(R.decode(R.encode(decoded))) == R.encode(decoded) and R.encode(decoded.empty) == '[]' and R.encode(decoded.object) == '{}', 'JSON round trips empty arrays and objects without changing their types')
	local invalid = {'', '01', '-', '1.', '1e', '[1,]', '{"x":1,}', 'true false', '"\n"', '"\\uD800"', '"\\uDC00"', '1e9999'}
	for _, data in ipairs(invalid) do check(rejects(function() R.decode(data) end), 'Invalid JSON is rejected: ' .. string.format('%q', data)) end
	check(R.sha256('abc') == 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad', 'SHA-256 matches the standard abc vector')
	check(R.sha256('') == 'e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855', 'SHA-256 matches the empty-input vector')
	local bytes = ''; for i = 0, 15 do bytes = bytes .. string.char(i) end
	local expected = '000102030405060708090a0b0c0d0e0f'
	check(uuid(thin(bytes)) == expected, 'Mach-O UUID is read from a thin image')
	local other = thin(string.rep('\255', 16)); local selected = thin(bytes)
	local fat = u32(0xcafebabe, true) .. u32(2, true)
	fat = fat .. u32(0x100000c, true) .. u32(0, true) .. u32(48, true) .. u32(#other, true) .. u32(0, true)
	fat = fat .. u32(0x100000c, true) .. u32(0x80000002, true) .. u32(48 + #other, true) .. u32(#selected, true) .. u32(0, true)
	check(uuid(fat .. other .. selected) == expected, 'Universal Mach-O prefers arm64e over the first arm64 slice')
	local wide = u32(0xcafebabf, true) .. u32(1, true) .. u32(0x100000c, true) .. u32(2, true)
	wide = wide .. u32(0, true) .. u32(40, true) .. u32(0, true) .. u32(#selected, true) .. u32(0, true) .. u32(0, true)
	check(uuid(wide .. selected) == expected, 'Universal Mach-O supports 64-bit slice offsets')
	check(rejects(function() uuid(selected:sub(1, 45)) end) and rejects(function() uuid(fat) end), 'Truncated load commands and out-of-bounds fat slices are rejected')
	local native = R.root .. '/build/mak4-hash'
	R.write(path('hash-input'), 'abc')
	local sum = 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad'
	check(R.capture({native, path('hash-input')}) == sum .. '  ' .. path('hash-input') .. '\n' and R.capture({native, '-a', '256', path('hash-input')}) == sum .. '  ' .. path('hash-input') .. '\n', 'Native file hashing defaults to SHA-256 and preserves explicit callers')
	check(R.capture({native}, {input = 'abc'}) == sum .. '  -\n', 'Native stream hashing matches the standard SHA-256 vector')
	local _, rejected = R.capture({native, '-a', '1'}, {check = false, err = path('hash.err')})
	check(rejected ~= 0, 'Unused SHA-1 mode is rejected')
	local reported = R.capture({'xcrun', 'dwarfdump', '--uuid', native}):match('UUID: ([%x-]+)')
	check(reported and R.image_uuid(native) == reported:lower():gsub('-', ''), 'Mach-O UUID agrees with the platform tool on a real binary')
	local literal = 'space \' " $() ; `command`\nline'
	check(R.capture({'/usr/bin/printf', '%s', literal}) == literal, 'Process arguments preserve spaces, quotes and shell metacharacters literally')
	check(table.concat(R.words([[-Dname="two words" '-Dpath=space path' "-Dslash=\q" ""]]), '|') == '-Dname=two words|-Dpath=space path|-Dslash=\\q|' and rejects(function() R.words('"unterminated') end), 'Ghidra VM arguments preserve quoted spaces, backslashes and empty arguments')
	check(R.capture({'/bin/cat'}, {input = 'request\n'}) == 'request\n', 'Piped process input is closed and output is collected')
	check(#R.capture({'luajit', '-e', 'io.write(string.rep("x",100000))'}) == 100000, 'Process output larger than a pipe buffer is drained')
	local _, code = R.capture({'/usr/bin/false'}, {check = false})
	check(code ~= 0 and rejects(function() R.run({'/usr/bin/false'}) end), 'Nonzero process exits propagate without being hidden')
	local cwd = R.absolute('.')
	R.mkdir(path('with spaces'))
	check(R.trim(R.capture({'/bin/pwd'}, {cwd = path('with spaces')})) == path('with spaces') and R.absolute('.') == cwd, 'Child working directory does not change the caller')
	check(rejects(function() R.capture({'/missing/mak4-command'}, {cwd = directory}) end) and R.absolute('.') == cwd, 'Failed process creation restores the working directory')
	local started = R.now()
	check(rejects(function() R.capture({'/bin/sleep', '10'}, {timeout = .03}) end) and R.now() - started < 2, 'Timed-out children are terminated and reaped within a bound')
	R.run({'/bin/sh', '-c', 'printf out; printf err >&2'}, {out = path('combined'), err = path('combined')})
	check(R.read(path('combined')) == 'outerr', 'Combined stdout and stderr share one file offset')
	local tools = path('fixture/scripts'); R.mkdir(tools)
	for _, name in ipairs({'research.lua', 'rea-session', 'rea-control-center', 'reverse'}) do R.write(tools .. '/' .. name, R.read(R.root .. '/scripts/' .. name)) end
	R.write(tools .. '/rea', [[#!/usr/bin/env luajit
local R = dofile((arg[0]:match('^(.*)/')) .. '/research.lua')
if arg[1] == 'inspect-native-dispatch-metadata' then
 local digest = R.exists(R.root .. '/bad-hash') and 'wrong' or R.hash(arg[2])
 io.write(R.encode({normalized_result={target_sha256=digest,result={objc_dispatch_implementations=R.array({
  {implementation_address='0x100350540',class_name='ControlCenter.StatusItem',selector='show'},
  {implementation_address='0x100001000',class_name='Unrelated',selector='ignore'},
 })}}}) .. '\n');os.exit(0)
end
for line in io.lines() do
 local request = R.decode(line)
 if request.id then
  local result = {tools=R.array()}
  if request.method == 'tools/call' then
   local args = request.params.arguments
   if args.exit then os.exit(1) end
   if args.malformed then io.write('{bad\n');io.flush();break end
   result = {name=request.params.name, arguments=args, isError=args.fail or false}
  end
  io.write('{"jsonrpc":"2.0","method":"notifications/message"}\n')
  io.write(R.encode({jsonrpc='2.0',id=request.id,result=result}) .. '\n');io.flush()
 end
end
]])
	R.run({'/bin/chmod', '+x', tools .. '/rea', tools .. '/rea-session', tools .. '/rea-control-center', tools .. '/reverse'})
	local function session(name, plan)
		R.json(path('plan.json'), R.array(plan))
		return R.capture({'luajit', tools .. '/rea-session', path('plan.json'), path(name)}, {check = false, err = path(name .. '.err'), timeout = 3})
	end
	local payload = {path = "a b's image", unicode = '\240\159\152\128', data = string.rep('x', 70000)}
	local _, status = session('session', {{name = 'open_binary', arguments = payload}, {name = 'close_binary'}})
	local response = R.decode(R.read(path('session/00-open_binary.json')))
	check(status == 0 and R.encode(response.arguments) == R.encode(payload), 'MCP framing preserves large Unicode payloads and ignores server notifications')
	check(R.exists(path('session/initialize.json')) and R.exists(path('session/tools.json')) and R.exists(path('session/01-close_binary.json')), 'MCP handshake, tool catalog and complete responses are retained')
	local prior = R.read(path('session/tools.json'))
	_, status = session('session', {})
	check(status ~= 0 and R.read(path('session/tools.json')) == prior, 'Existing MCP evidence is never overwritten')
	_, status = session('unsafe', {{name = 'rename_symbol'}})
	check(status ~= 0 and not R.exists(path('unsafe')), 'Unapproved REA operations are rejected before starting a server')
	_, status = session('tool-error', {{name = 'binary_overview', arguments = {fail = true}}})
	check(status ~= 0 and R.decode(R.read(path('tool-error/00-binary_overview.json'))).isError, 'REA tool failures remain failures and retain their full response')
	_, status = session('bad-json', {{name = 'binary_overview', arguments = {malformed = true}}})
	check(status ~= 0 and not R.exists(path('bad-json/00-binary_overview.json')), 'Malformed server responses fail without fabricated evidence')
	_, status = session('early-exit', {{name = 'binary_overview', arguments = {exit = true}}})
	check(status ~= 0, 'Early server exit cannot be mistaken for a successful analysis')
	local fixture = path('fixture')
	R.setenv('MAK4_RESEARCH', fixture .. '/research'); R.mkdir(fixture .. '/bin'); R.mkdir(fixture .. '/research/local/binaries')
	R.write(fixture .. '/bin/xcrun', [[#!/usr/bin/env luajit
local R=dofile((arg[0]:match('^(.*)/')) .. '/../scripts/research.lua')
if arg[1]=='lipo' then R.write(arg[6],R.read(arg[2]))
elseif arg[1]=='llvm-objdump' then print('0000000100252038\n00000001000e1d00')
else os.exit(1) end
]])
	R.run({'/bin/chmod', '+x', fixture .. '/bin/xcrun'})
	local previousPath = os.getenv('PATH'); R.setenv('PATH', fixture .. '/bin:' .. previousPath)
	local source, target = fixture .. '/research/local/binaries/ControlCenter', fixture .. '/research/local/binaries/ControlCenter-arm64e'
	R.write(source, selected)
	_, status = R.capture({tools .. '/rea-control-center', path('wrong-build'), '--placement'}, {check = false, err = path('recipe.err'), timeout = 3})
	check(status ~= 0 and not R.exists(path('wrong-build/plan.json')), 'Control Center placement refuses an unadmitted image UUID')
	local admitted = ('222bb8872e443d95bed581f8c80d8805'):gsub('..', function(h) return string.char(tonumber(h, 16)) end)
	R.write(source, thin(admitted))
	_, status = R.capture({tools .. '/rea-control-center', path('conflicting-build')}, {check = false, err = path('recipe.err'), timeout = 3})
	check(status ~= 0 and R.read(target) == selected, 'A different existing extracted image is preserved')
	assert(os.remove(target))
	_, status = R.capture({tools .. '/rea-control-center', path('admitted-build'), '--placement'}, {check = false, err = path('recipe.err'), timeout = 3})
	check(status == 0 and R.decode(R.read(path('admitted-build/target.json'))).uuid == '222bb8872e443d95bed581f8c80d8805', 'The admitted Control Center survey preserves target identity')
	local plan = R.decode(R.read(path('admitted-build/plan.json')))
	local seeds = R.read(path('admitted-build/seeds.tsv'))
	check(plan[3].name == 'batch_decompile' and #plan[3].arguments.addresses == 7 and seeds:find('0x100252038', 1, true) and not seeds:find('Unrelated', 1, true), 'Placement plans retain verified entry points and filter unrelated dispatch metadata')
	R.write(fixture .. '/bad-hash', '')
	_, status = R.capture({tools .. '/rea-control-center', path('wrong-dispatch')}, {check = false, err = path('recipe.err'), timeout = 3})
	check(status ~= 0 and not R.exists(path('wrong-dispatch/plan.json')), 'Dispatch metadata from a different target hash is rejected')
	R.setenv('PATH', previousPath)
	R.mkdir(fixture .. '/research/local/projects')
	R.write(fixture .. '/research/local/binaries/SkyLight', selected)
	local ready = fixture .. '/research/local/projects/SkyLight.ready'; R.write(ready, 'different-build\n')
	_, status = R.capture({tools .. '/reverse', 'decompile', 'SkyLight'}, {check = false, err = path('reverse.err'), timeout = 3})
	check(status ~= 0 and R.read(ready) == 'different-build\n' and R.read(path('reverse.err')):find('No imported project', 1, true), 'Read-only export refuses a project imported from a different image')
	_, status = R.capture({tools .. '/reverse', 'label', 'ControlCenter'}, {check = false, err = path('reverse.err'), timeout = 3})
	check(status ~= 0 and R.read(path('reverse.err')):find('explicit --pid', 1, true), 'Live Control Center labeling requires an explicit PID before probing')
	_, status = R.capture({tools .. '/reverse', 'analyze', 'SkyLight', '--analysis-seconds', '0'}, {check = false, err = path('reverse.err'), timeout = 3})
	check(status ~= 0 and R.read(path('reverse.err')):find('must be positive', 1, true), 'Nonpositive analysis timeouts are rejected before starting Ghidra')
	_, status = R.capture({tools .. '/reverse', 'ask', 'SkyLight', 'question'}, {check = false, err = path('reverse.err'), timeout = 3})
	check(status ~= 0 and R.read(path('reverse.err')):find('usage:', 1, true), 'The research CLI cannot launch an external coding agent')
	local ffi = require('ffi'); ffi.cdef[[int unsetenv(const char *);]]
	local previousPrefix = os.getenv('HOMEBREW_PREFIX')
	R.setenv('HOMEBREW_PREFIX', path('custom brew prefix'))
	check(R.brewprefix() == path('custom brew prefix'), 'Research toolchain lookup honours a custom Homebrew prefix')
	if previousPrefix then R.setenv('HOMEBREW_PREFIX', previousPrefix) else ffi.C.unsetenv('HOMEBREW_PREFIX') end
	for _, name in ipairs({'rea', 'rea-session', 'rea-swiftc', 'rea-control-center', 'reverse', 'research.lua'}) do check(loadfile(R.root .. '/scripts/' .. name) ~= nil, name .. ' parses as Lua') end
end
local ok, err = pcall(test)
R.run({'/bin/rm', '-rf', directory})
if not ok then io.stderr:write(tostring(err), '\n'); os.exit(1) end
print('Research tools: ' .. passed .. ' passed')
