-- C tokenizer shared by demacro.lua and rename.lua. Concatenating the
-- token strings reproduces the source exactly.
local M = {}
local byte = string.byte
local sub = string.sub
local find = string.find
local char = string.char

local CHARS = {}
local KIND = {}
local ALNUM = {}
for b = 0, 255 do
	CHARS[b] = char(b)
	local a = (b >= 65 and b <= 90) or (b >= 97 and b <= 122) or b == 95
	local d = b >= 48 and b <= 57
	ALNUM[b] = a or d
	if a then
		KIND[b] = 1
	elseif b == 47 then
		KIND[b] = 2
	elseif b == 34 or b == 39 then
		KIND[b] = 3
	elseif b == 32 or (b >= 9 and b <= 13) then
		KIND[b] = 4
	elseif d then
		KIND[b] = 5
	else
		KIND[b] = 0
	end
end

function M.tokens(src)
	local t, k, i, n = {}, 0, 1, #src
	while i <= n do
		local b = byte(src, i)
		local kd = KIND[b]
		local j
		if kd == 1 then
			j = i + 1
			while j <= n and ALNUM[byte(src, j)] do
				j = j + 1
			end
			k = k + 1
			t[k] = { k = 'id', s = sub(src, i, j - 1) }
		elseif kd == 2 and byte(src, i + 1) == 42 then
			j = (select(2, find(src, '*/', i + 2, true)) or n) + 1
			k = k + 1
			t[k] = { k = 'sp', s = sub(src, i, j - 1) }
		elseif kd == 2 and byte(src, i + 1) == 47 then
			j = find(src, '\n', i + 2, true) or n + 1
			k = k + 1
			t[k] = { k = 'sp', s = sub(src, i, j - 1) }
		elseif kd == 3 then
			j = i + 1
			while j <= n do
				local d = byte(src, j)
				if d == 92 then
					j = j + 2
				elseif d == b then
					j = j + 1
					break
				else
					j = j + 1
				end
			end
			k = k + 1
			t[k] = { k = 'str', s = sub(src, i, j - 1) }
		elseif kd == 4 then
			j = i + 1
			while j <= n and KIND[byte(src, j)] == 4 do
				j = j + 1
			end
			k = k + 1
			t[k] = { k = 'sp', s = sub(src, i, j - 1) }
		elseif kd == 5 then
			j = i + 1
			while j <= n do
				local d = byte(src, j)
				if not ALNUM[d] and d ~= 46 then
					break
				end
				j = j + 1
			end
			k = k + 1
			t[k] = { k = 'num', s = sub(src, i, j - 1) }
		else
			j = i + 1
			k = k + 1
			t[k] = { k = 'op', s = CHARS[b] }
		end
		i = j
	end
	return t
end

-- Fast zero-allocation scanner for non-whitespace/comment tokens: invokes
-- cb(kind, start_idx, end_idx) where kind is 'id', 'str', 'num', or 'op'.
function M.scan_code(src, cb)
	local i, n = 1, #src
	while i <= n do
		local b = byte(src, i)
		local kd = KIND[b]
		local j
		if kd == 1 then
			j = i + 1
			while j <= n and ALNUM[byte(src, j)] do
				j = j + 1
			end
			cb('id', i, j - 1)
		elseif kd == 2 and byte(src, i + 1) == 42 then
			j = (select(2, find(src, '*/', i + 2, true)) or n) + 1
		elseif kd == 2 and byte(src, i + 1) == 47 then
			j = find(src, '\n', i + 2, true) or n + 1
		elseif kd == 3 then
			j = i + 1
			while j <= n do
				local d = byte(src, j)
				if d == 92 then
					j = j + 2
				elseif d == b then
					j = j + 1
					break
				else
					j = j + 1
				end
			end
			cb('str', i, j - 1)
		elseif kd == 4 then
			j = i + 1
			while j <= n and KIND[byte(src, j)] == 4 do
				j = j + 1
			end
		elseif kd == 5 then
			j = i + 1
			while j <= n do
				local d = byte(src, j)
				if not ALNUM[d] and d ~= 46 then
					break
				end
				j = j + 1
			end
			cb('num', i, j - 1)
		else
			j = i + 1
			cb('op', i, i)
		end
		i = j
	end
end

return M
