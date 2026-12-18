#!/usr/bin/env luajit
-- Compare a C file's unoptimized LLVM IR between a revision and the work tree.
--   luajit scripts/irdiff.lua [-v] [-r REV] FILE...
-- Each file is compiled with the flags make uses for it, at -O0 without debug
-- information, so a rewrite that keeps the meaning keeps the IR. Functions
-- whose IR differs are listed; -v prints their differences. REV defaults to
-- HEAD. The exit status is 1 when any function differs.
local dir = debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.'
local proc = dofile(dir .. '/proc.lua')

local verbose, rev, files = false, 'HEAD', {}
local i = 1
while i <= #arg do
	if arg[i] == '-v' then
		verbose = true
	elseif arg[i] == '-r' then
		i = i + 1
		rev = arg[i]
	else
		files[#files + 1] = arg[i]
	end
	i = i + 1
end
if #files == 0 then
	io.stderr:write('usage: irdiff.lua [-v] [-r REV] FILE...\n')
	os.exit(2)
end

local function words(line)
	local list = {}
	for w in line:gmatch('%S+') do
		list[#list + 1] = w
	end
	return list
end

-- The compile command make would run for file, reduced to its flags.
local function command(target, file)
	local out = proc.capture({ 'make', '-n', '-W', file, 'AUTO_INSTALL=0', target })
	-- Join continuations. pkg-config supplies include paths; any other
	-- substitution only names things, so a fixed token keeps both
	-- compilations alike.
	out = out:gsub('\\\n', ' '):gsub('%$(%b())', function(cmd)
		if cmd:find('pkg-config', 1, true) then
			return (proc.capture({ 'sh', '-c', cmd:sub(2, -2) }):gsub('%s+', ' '))
		end
		return 'irdiff'
	end)
	for l in out:gmatch('[^\n]+') do
		l = l:match('^%s*(.-)$')
		if l:find(' ' .. file, 1, true) and l:match('^%S*cc ') then
			return l
		end
	end
end

local function flags(file)
	local line = command('production', file) or command('test-suite', file)
	if not line then
		return nil
	end
	local w, keep, skip, arch = words(line), {}, false, nil
	for k = 2, #w do
		local a = w[k]
		if skip then
			skip = false
		elseif a == '-o' or a == '-framework' or a == '-arch' then
			skip = a ~= '-arch'
			-- IR comes from one architecture; keep the first.
			if a == '-arch' then
				if not arch then
					arch = w[k + 1]
					keep[#keep + 1] = a
					keep[#keep + 1] = arch
				end
				skip = true
			end
		elseif a:match('^%-[DIUWfsm]') and not a:match('^%-Wl') or a == '-std=c99' then
			keep[#keep + 1] = a
		end
	end
	return keep
end

local function ir(file, flaglist, out)
	local argv = { 'cc' }
	for _, f in ipairs(flaglist) do
		argv[#argv + 1] = f
	end
	for _, f in ipairs({ '-O0', '-Xclang', '-disable-O0-optnone', '-g0', '-S',
	                    '-emit-llvm', '-Wno-everything', file, '-o', out }) do
		argv[#argv + 1] = f
	end
	local r = proc.run(argv)
	if not r.ok then
		io.stderr:write(r.err)
	end
	return r.ok
end

-- Clang numbers string constants and blocks in file order, so one new
-- string renumbers every later one. Drop the numbers.
local function unnumber(s)
	return (s:gsub('(@[%w_.$]-)%.%d+%f[^%w.]', '%1'))
end

-- Function name -> normalized body. Names that only differed by number get
-- an ordinal in file order.
local function functions(path)
	local data = proc.read_file(path)
	local fns, seen, name, body = {}, {}, nil, nil
	for line in data:gmatch('[^\n]*') do
		local n = line:match('^define [^@]*@([%w_.$"]+)%(')
		if n then
			n = unnumber('@' .. n):sub(2)
			seen[n] = (seen[n] or 0) + 1
			name, body = seen[n] > 1 and n .. '#' .. seen[n] or n, {}
		end
		if name then
			line = unnumber(line:gsub(', ![%w_.]+ ![0-9]+', ''):gsub(' ![%w_.]+ ![0-9]+', '')
			           :gsub('#[0-9]+', '#N'))
			body[#body + 1] = line
			if line == '}' then
				fns[name] = table.concat(body, '\n')
				name = nil
			end
		end
	end
	return fns
end

local status = 0
for _, file in ipairs(files) do
	local f = flags(file)
	if not f then
		io.stderr:write(file .. ': no compile command found\n')
		status = 2
	else
		local base = file:match('^(.*)/') or '.'
		local old = base .. '/.irdiff-' .. file:match('[^/]+$')
		local src = proc.capture({ 'git', 'show', rev .. ':' .. file })
		proc.write_file(old, src)
		local tmp = proc.mkdtemp(proc.tmpdir() .. '/irdiff')
		local ok = ir(old, f, tmp .. '/old.ll') and ir(file, f, tmp .. '/new.ll')
		os.remove(old)
		if ok then
			local a, b = functions(tmp .. '/old.ll'), functions(tmp .. '/new.ll')
			local changed = {}
			for n, body in pairs(b) do
				if a[n] ~= body then
					changed[#changed + 1] = (a[n] and '~' or '+') .. n
				end
			end
			for n in pairs(a) do
				if not b[n] then
					changed[#changed + 1] = '-' .. n
				end
			end
			table.sort(changed)
			if #changed == 0 then
				print(file .. ': IR identical')
			else
				status = 1
				print(file .. ': ' .. table.concat(changed, ' '))
				if verbose then
					for _, c in ipairs(changed) do
						local n = c:sub(2)
						proc.write_file(tmp .. '/a', a[n] or '')
						proc.write_file(tmp .. '/b', b[n] or '')
						io.write(proc.capture({ 'diff', tmp .. '/a', tmp .. '/b' }))
					end
				end
			end
		else
			status = 2
		end
		proc.rm_rf(tmp)
	end
end
os.exit(status)
