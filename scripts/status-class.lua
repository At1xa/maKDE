#!/usr/bin/env luajit
local dir = arg[0]:match('^(.*)/') or '.'
local proc = dofile(dir .. '/proc.lua')

local prefix = assert(arg[1], 'usage: status-class.lua PREFIX FILE...')
local parts = {}
for i = 2, #arg do
	local path = arg[i]
	parts[#parts + 1] = path .. '\0' .. proc.sha256(proc.read_file(path)) .. '\n'
end
io.write(prefix .. '_' .. proc.sha256(table.concat(parts)):sub(1, 16) .. '\n')
