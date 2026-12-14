-- C tokenizer shared by demacro.lua and rename.lua. Concatenating the
-- token strings reproduces the source exactly.
local M = {}

function M.tokens(src)
	local t, i, n = {}, 1, #src
	while i <= n do
		local c = src:sub(i, i)
		local j
		if c:match('[%a_]') then
			j = src:find('[^%w_]', i) or n + 1
			t[#t + 1] = { k = 'id', s = src:sub(i, j - 1) }
		elseif src:sub(i, i + 1) == '/*' then
			j = (select(2, src:find('%*/', i + 2)) or n) + 1
			t[#t + 1] = { k = 'sp', s = src:sub(i, j - 1) }
		elseif src:sub(i, i + 1) == '//' then
			j = src:find('\n', i) or n + 1
			t[#t + 1] = { k = 'sp', s = src:sub(i, j - 1) }
		elseif c == '"' or c == "'" then
			j = i + 1
			while j <= n do
				local d = src:sub(j, j)
				if d == '\\' then
					j = j + 2
				elseif d == c then
					j = j + 1
					break
				else
					j = j + 1
				end
			end
			t[#t + 1] = { k = 'str', s = src:sub(i, j - 1) }
		elseif c:match('%s') then
			j = src:find('%S', i) or n + 1
			t[#t + 1] = { k = 'sp', s = src:sub(i, j - 1) }
		elseif c:match('%d') then
			j = src:find('[^%w_.]', i) or n + 1
			t[#t + 1] = { k = 'num', s = src:sub(i, j - 1) }
		else
			j = i + 1
			t[#t + 1] = { k = 'op', s = c }
		end
		i = j
	end
	return t
end

return M
