#!/usr/bin/env luajit
-- Rename C identifiers outside strings and comments.
--   luajit scripts/rename.lua OLD=NEW... -- FILE...
-- Each OLD must be a whole identifier. A NEW that already appears in a file
-- is reported, since the rename could merge two names.
local dir = debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.'
local tokens = dofile(dir .. '/ctokens.lua').tokens

local map, files, sep = {}, {}, false
for _, a in ipairs(arg) do
	if a == '--' then
		sep = true
	elseif sep then
		files[#files + 1] = a
	else
		local old, new = a:match('^([%a_][%w_]*)=([%a_][%w_]*)$')
		if not old then
			io.stderr:write('rename.lua: bad pair ' .. a .. '\n')
			os.exit(2)
		end
		map[old] = new
	end
end
if not next(map) or #files == 0 then
	io.stderr:write('usage: rename.lua OLD=NEW... -- FILE...\n')
	os.exit(2)
end

local status = 0
for _, file in ipairs(files) do
	local f = assert(io.open(file, 'rb'))
	local t = tokens(f:read('*a'))
	f:close()
	local present, count = {}, 0
	for _, tk in ipairs(t) do
		if tk.k == 'id' then
			present[tk.s] = true
		end
	end
	for old, new in pairs(map) do
		if present[new] and present[old] and old ~= new then
			io.stderr:write(file .. ': ' .. new .. ' already exists\n')
			status = 1
		end
	end
	for _, tk in ipairs(t) do
		if tk.k == 'id' and map[tk.s] then
			tk.s = map[tk.s]
			count = count + 1
		end
	end
	if count > 0 then
		local out = {}
		for i, tk in ipairs(t) do
			out[i] = tk.s
		end
		f = assert(io.open(file, 'wb'))
		f:write(table.concat(out))
		f:close()
		print(file .. ': ' .. count .. ' renamed')
	end
end
os.exit(status)
