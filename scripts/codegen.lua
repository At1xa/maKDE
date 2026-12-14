#!/usr/bin/env luajit
-- Machine-code equivalence for refactors.
--   luajit scripts/codegen.lua save DIR   record every Mach-O image in build/
--   luajit scripts/codegen.lua diff DIR   compare build/ against DIR
-- An image whose __TEXT,__text bytes are unchanged is equivalent. Otherwise
-- functions are compared with addresses and immediates removed, which names
-- the functions a change reached.
local dir = debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.'
local proc = dofile(dir .. '/proc.lua')

local function images()
	local list = {}
	for _, name in ipairs(proc.ls('build')) do
		local path = 'build/' .. name
		local f = not proc.is_dir(path) and io.open(path, 'rb')
		if f then
			local magic = f:read(4)
			f:close()
			if magic == '\207\250\237\254' then
				list[#list + 1] = name
			end
		end
	end
	table.sort(list)
	return list
end

local function text_hash(path)
	local out, code = proc.capture({ 'otool', '-X', '-s', '__TEXT', '__text', path })
	return code == 0 and proc.sha256(out) or 'none'
end

-- Function name -> hash of its normalized instructions.
local function functions(path)
	local out = proc.capture({ 'objdump', '-d', '--macho', '--no-leading-addr',
	                          '--no-show-raw-insn', path })
	local fns, name, body = {}, nil, {}
	local function flush()
		if name then
			fns[name] = proc.sha256(table.concat(body, '\n'))
		end
	end
	for line in out:gmatch('[^\n]+') do
		local label = line:match('^([%w_.$]+):$')
		if label then
			flush()
			name, body = label, {}
		elseif name and line:sub(1, 1) == '\t' then
			body[#body + 1] = line:gsub('0x%x+', 'N'):gsub('#%-?%d+', '#N')
		end
	end
	flush()
	return fns
end

local function save(out)
	proc.mkdir_p(out)
	for _, name in ipairs(images()) do
		local path, lines = 'build/' .. name, {}
		lines[1] = 'text ' .. text_hash(path)
		for fn, hash in pairs(functions(path)) do
			lines[#lines + 1] = fn .. ' ' .. hash
		end
		proc.write_file(out .. '/' .. name, table.concat(lines, '\n') .. '\n')
	end
end

local function load(path)
	local data = proc.read_file(path)
	local t = {}
	for k, v in data:gmatch('(%S+) (%S+)\n') do
		t[k] = v
	end
	return t
end

local function diff(base)
	local changed = 0
	for _, name in ipairs(images()) do
		local old = proc.exists(base .. '/' .. name) and load(base .. '/' .. name)
		local path = 'build/' .. name
		if not old then
			print(name .. ': new image')
		elseif old.text ~= text_hash(path) then
			local now, report = functions(path), {}
			for fn, hash in pairs(now) do
				if not old[fn] then
					report[#report + 1] = '+' .. fn
				elseif old[fn] ~= hash then
					report[#report + 1] = '~' .. fn
				end
			end
			for fn in pairs(old) do
				if fn ~= 'text' and not now[fn] then
					report[#report + 1] = '-' .. fn
				end
			end
			table.sort(report)
			changed = changed + 1
			print(name .. ': ' .. (#report > 0 and table.concat(report, ' ') or 'layout only'))
		end
	end
	if changed == 0 then
		print('codegen: identical')
	end
	return changed
end

local cmd, arg1 = arg[1], arg[2]
if cmd == 'save' and arg1 then
	save(arg1)
elseif cmd == 'diff' and arg1 then
	os.exit(diff(arg1) == 0 and 0 or 1)
else
	io.stderr:write('usage: codegen.lua save|diff DIR\n')
	os.exit(2)
end
