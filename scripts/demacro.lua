#!/usr/bin/env luajit
-- Expand a C file's own alias macros in place.
--   luajit scripts/demacro.lua [-n] FILE [NAME...]
-- Without NAMEs every expression macro defined in FILE is expanded: object-like
-- aliases, function-like expression macros and token-pasting namespaces.
-- Macros whose bodies hold statements, control flow or stringizing are left
-- alone and listed, since they need a hand rewrite. -n only lists.
-- Arguments that are a single token lose their parameter parentheses.

local function tokens(src)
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

local function join(t, a, b)
	local out = {}
	for i = a, b do
		out[#out + 1] = t[i].s
	end
	return table.concat(out)
end

-- Parse "#define NAME(params) body" lines, joining continuations.
local function definitions(src)
	local defs, order = {}, {}
	local lines, i = {}, 0
	for line in (src .. '\n'):gmatch('([^\n]*)\n') do
		lines[#lines + 1] = line
	end
	while i < #lines do
		i = i + 1
		local first, last = i, i
		local text = lines[i]
		while text:sub(-1) == '\\' and last < #lines do
			last = last + 1
			text = text:sub(1, -2) .. ' ' .. lines[last]
		end
		local name, rest = text:match('^#%s*define%s+([%a_][%w_]*)(.*)$')
		if name then
			local params, body = rest:match('^%(([^)]*)%)%s*(.*)$')
			local d = { name = name, first = first, last = last }
			if params then
				d.params = {}
				for p in params:gmatch('[^,%s]+') do
					d.params[#d.params + 1] = p
				end
				d.body = body
			else
				d.body = rest:match('^%s*(.-)%s*$')
			end
			if not defs[name] then
				order[#order + 1] = name
			end
			defs[name] = d
		end
		i = last
	end
	return defs, order, lines
end

local function expandable(d)
	local b = d.body
	if b == '' or b:find(';') or b:find('[{}]') or b:find('%f[%w_]return%f[^%w_]')
	   or b:find('%f[%w_]goto%f[^%w_]') or b:find('%f[%w_]continue%f[^%w_]')
	   or b:find('%f[%w_]break%f[^%w_]') or b:find('%f[%w_]if%f[^%w_]')
	   or b:find('%f[%w_]for%f[^%w_]') or b:find('%f[%w_]while%f[^%w_]')
	   or b:find('%f[%w_]do%f[^%w_]') or b:find('__VA_ARGS__')
	   or b:find('^%s*"') then
		return false
	end
	-- Stringizing (#p) cannot be expanded textually; pasting (##) can.
	if b:gsub('##', ''):find('#') then
		return false
	end
	-- Only aliases: an identifier, one call, or a token paste. Macros with
	-- their own logic become named functions by hand.
	if d.name == 'LEN' or d.name:match('^[%l_]') then
		return false
	end
	b = b:match('^%s*(.-)%s*$')
	while b:match('^%b()$') do
		b = b:sub(2, -2):match('^%s*(.-)%s*$')
	end
	return b:match('^[%a_][%w_]*$') or b:match('^[%a_][%w_]*%s*%b()$')
	       or b:match('^[%a_][%w_]*%s*##%s*[%a_][%w_]*$')
end

-- "X(a) Y(a)" where Y stringizes is the two-level idiom that expands a
-- before stringizing it. Removing X would stringize the unexpanded name.
local function feeds_stringize(d, defs)
	local callee = d.body:match('^%s*([%a_][%w_]*)%s*%(')
	local target = callee and defs[callee]
	return target and target.body:gsub('##', ''):find('#') ~= nil
end

-- Remove "(x)" around a parameter whose argument is a single token.
local function simple(arg)
	local a = arg:match('^%s*(.-)%s*$')
	-- Identifiers, member chains, calls and subscripts bind tighter than
	-- anything a macro body can wrap them in.
	local rest = a:match('^[%a_][%w_]*(.*)$')
	if not rest then
		return a:match('^%d[%w.]*$') or a:match('^"[^"]*"$')
	end
	while rest ~= '' do
		local after = rest:match('^%b()(.*)$') or rest:match('^%b[](.*)$')
		              or rest:match('^%.[%a_][%w_]*(.*)$')
		              or rest:match('^%->[%a_][%w_]*(.*)$')
		if not after then
			return nil
		end
		rest = after
	end
	return a
end

local function substitute(d, args)
	local body = d.body
	local map = {}
	for i, p in ipairs(d.params) do
		map[p] = (args[i] or ''):match('^%s*(.-)%s*$')
	end
	local bt = tokens(body)
	local out = {}
	local i = 1
	while i <= #bt do
		local tk = bt[i]
		if tk.k == 'id' and map[tk.s] then
			local a = map[tk.s]
			-- Drop parentheses only when they wrap exactly this parameter.
			local prev, nxt = out[#out], bt[i + 1]
			if prev == '(' and nxt and nxt.s == ')' and simple(a) then
				local before = out[#out - 1]
				-- Keep "f(x)" call parentheses; drop only grouping ones.
				if not (before and before:match('[%w_]$')) then
					out[#out] = nil
					out[#out + 1] = a
					i = i + 2
					goto continue
				end
			end
			out[#out + 1] = a
		elseif tk.s == '#' and bt[i + 1] and bt[i + 1].s == '#' then
			-- Token pasting: drop "##" and surrounding blanks.
			while #out > 0 and out[#out]:match('^%s+$') do
				out[#out] = nil
			end
			i = i + 2
			while bt[i] and bt[i].k == 'sp' do
				i = i + 1
			end
			goto continue
		else
			out[#out + 1] = tk.s
		end
		i = i + 1
		::continue::
	end
	return table.concat(out)
end

local function expand(src, defs, names)
	local t = tokens(src)
	local out, i, count = {}, 1, 0
	while i <= #t do
		local tk = t[i]
		local d = tk.k == 'id' and names[tk.s] and defs[tk.s]
		if d and not d.params then
			out[#out + 1] = d.body
			count = count + 1
			i = i + 1
		elseif d then
			local j = i + 1
			while t[j] and t[j].k == 'sp' do
				j = j + 1
			end
			if not t[j] or t[j].s ~= '(' then
				out[#out + 1] = tk.s
				i = i + 1
			else
				local depth, args, start = 1, {}, j + 1
				local k = j + 1
				while k <= #t and depth > 0 do
					local s = t[k].s
					if s == '(' or s == '[' or s == '{' then
						depth = depth + 1
					elseif s == ')' or s == ']' or s == '}' then
						depth = depth - 1
					end
					if (depth == 0 and s == ')') or (depth == 1 and s == ',' ) then
						args[#args + 1] = join(t, start, k - 1)
						start = k + 1
					end
					k = k + 1
				end
				if #args == 1 and args[1]:match('^%s*$') and #d.params == 0 then
					args = {}
				end
				out[#out + 1] = substitute(d, args)
				count = count + 1
				i = k
			end
		else
			out[#out + 1] = tk.s
			i = i + 1
		end
	end
	return table.concat(out), count
end

local dry = arg[1] == '-n'
local file = dry and arg[2] or arg[1]
if not file then
	io.stderr:write('usage: demacro.lua [-n] FILE [NAME...]\n')
	os.exit(2)
end
local f = assert(io.open(file, 'rb'))
local src = f:read('*a')
f:close()

local defs, order, lines = definitions(src)
local wanted = {}
for i = dry and 3 or 2, #arg do
	wanted[arg[i]] = true
end
local names, skipped = {}, {}
for _, name in ipairs(order) do
	local d = defs[name]
	if next(wanted) then
		if wanted[name] then
			names[name] = true
		end
	elseif expandable(d) and not feeds_stringize(d, defs) then
		names[name] = true
	else
		skipped[#skipped + 1] = name
	end
end

if dry then
	local list = {}
	for _, name in ipairs(order) do
		if names[name] then
			list[#list + 1] = name
		end
	end
	print('expand: ' .. table.concat(list, ' '))
	print('manual: ' .. table.concat(skipped, ' '))
	os.exit(0)
end

-- Drop the definitions, then expand uses until none remain.
local keep = {}
local drop = {}
for name in pairs(names) do
	for l = defs[name].first, defs[name].last do
		drop[l] = true
	end
end
for l, line in ipairs(lines) do
	if not drop[l] then
		keep[#keep + 1] = line
	end
end
src = table.concat(keep, '\n')
local total = 0
for _ = 1, 8 do
	local n
	src, n = expand(src, defs, names)
	total = total + n
	if n == 0 then
		break
	end
end
f = assert(io.open(file, 'wb'))
f:write(src)
f:close()
print(file .. ': expanded ' .. total .. ' uses')
