#!/usr/bin/env luajit
-- Split comma-operator chains into one statement per line.
--   luajit scripts/decomma.lua FILE...
--   a(), b = c, d();          ->  a(); b = c; d();
--   return free(p), f(x);     ->  free(p); return f(x);
--   return (void)(x = y);     ->  x = y; return;     (in void functions)
-- A chain that was the body of an unbraced if, else, for or while gets
-- braces. Declarations, ternaries and preprocessor lines are left alone.
-- Prove the result with codegen.lua.
local dir = debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.'
local tokens = dofile(dir .. '/ctokens.lua').tokens

local control = { ['if'] = true, ['while'] = true, ['for'] = true, ['switch'] = true }
local typewords = {
	int = 1, char = 1, unsigned = 1, signed = 1, long = 1, short = 1,
	double = 1, float = 1, void = 1, struct = 1, union = 1, enum = 1,
	const = 1, static = 1, volatile = 1, register = 1, extern = 1,
	typedef = 1, inline = 1, __block = 1, __unsafe_unretained = 1,
	__strong = 1, __weak = 1,
}
local keywords = {
	['return'] = 1, ['if'] = 1, ['else'] = 1, ['while'] = 1, ['for'] = 1,
	['do'] = 1, ['switch'] = 1, ['case'] = 1, ['default'] = 1, ['goto'] = 1,
	['break'] = 1, ['continue'] = 1, sizeof = 1,
}

-- Mark tokens on preprocessor lines.
local function mark_preprocessor(t)
	local i, line_start = 1, true
	while i <= #t do
		local tk = t[i]
		if line_start and tk.s == '#' then
			while i <= #t do
				t[i].pp = true
				if t[i].k == 'sp' and t[i].s:find('\n') and not (t[i - 1] and t[i - 1].s == '\\') then
					break
				end
				i = i + 1
			end
			line_start = true
		else
			if tk.k == 'sp' then
				if tk.s:find('\n') then
					line_start = true
				end
			else
				line_start = false
			end
		end
		i = i + 1
	end
end

-- Source text from significant token a to b, with its own spacing.
local t_all
local function text(list, a, b)
	local out = {}
	for i = list[a].at, list[b].at do
		out[#out + 1] = t_all[i].s
	end
	return (table.concat(out):gsub('%s*\n%s*', ' '))
end

-- Split s[a..b] at top-level commas; nil if a ternary or brace is involved.
local function parts(s, a, b)
	local depth, start, out = 0, a, {}
	for i = a, b do
		local v = s[i].s
		if v == '(' or v == '[' then
			depth = depth + 1
		elseif v == ')' or v == ']' then
			depth = depth - 1
		elseif v == '{' or v == '}' then
			return nil
		elseif depth == 0 and (v == '?' or v == ':') then
			return nil
		elseif depth == 0 and v == ',' then
			out[#out + 1] = { start, i - 1 }
			start = i + 1
		end
	end
	out[#out + 1] = { start, b }
	return out
end

-- A declaration starts with a type word, or with "Type name" / "Type *name".
local function declaration(s, a)
	local first, second = s[a], s[a + 1]
	if first.k ~= 'id' then
		return false
	end
	if typewords[first.s] then
		return true
	end
	if keywords[first.s] then
		return false
	end
	return second and (second.k == 'id' or (second.s == '*' and s[a + 2] and s[a + 2].k == 'id'
	       and s[a + 3] and (s[a + 3].s == '=' or s[a + 3].s == ',' or s[a + 3].s == ';' or s[a + 3].s == '[')))
end

local function process(src)
	local t = tokens(src)
	t_all = t
	mark_preprocessor(t)
	local s = {}
	for at, tk in ipairs(t) do
		if tk.k ~= 'sp' and not tk.pp then
			tk.at = at
			s[#s + 1] = tk
		end
	end
	-- Statement starts: after ; { } or a control header, else or do.
	local open, header_end, macro_head = {}, {}, {}
	for i, tk in ipairs(s) do
		if tk.s == '(' then
			open[#open + 1] = i
		elseif tk.s == ')' then
			local o = table.remove(open)
			if o and s[o - 1] and control[s[o - 1].s] then
				header_end[i] = true
			end
			-- A macro such as REP(i, n) or FOR_EACH(e) that heads a statement:
			-- NAME(...) at a statement start followed by another statement.
			local name = o and s[o - 1]
			local before, after = o and s[o - 2], s[i + 1]
			if name and name.k == 'id' and not keywords[name.s] and not typewords[name.s] and (not before or before.s == ';' or before.s == '{'
			   or before.s == '}') and after and (after.k == 'id' or after.s == '{') then
				header_end[i] = true
				macro_head[o - 1] = true
			end
		end
	end
	local edits, changed = {}, 0
	local depth, i = 0, 1
	while i <= #s do
		local tk, prev = s[i], s[i - 1]
		if tk.s == '(' or tk.s == '[' then
			depth = depth + 1
		elseif tk.s == ')' or tk.s == ']' then
			depth = depth - 1
		end
		local start = depth == 0 and tk.s ~= '(' and tk.s ~= ')' and (not prev or prev.s == ';' or prev.s == '{' or prev.s == '}'
		              or header_end[i - 1] or prev.s == 'else' or prev.s == 'do')
		local decl = start and declaration(s, i)
		if decl then
			-- Skip the whole declaration, initializer braces included.
			local d = 0
			while i <= #s and not (d == 0 and s[i].s == ';') do
				local v = s[i].s
				-- A function body follows its parameter list.
				if d == 0 and v == '{' and s[i - 1].s == ')' then
					break
				end
				if v == '(' or v == '[' or v == '{' then
					d = d + 1
				elseif v == ')' or v == ']' or v == '}' then
					d = d - 1
				end
				i = i + 1
			end
		elseif start and tk.s ~= ';' and tk.s ~= '{' and tk.s ~= '}' and not macro_head[i] 
		   and not (keywords[tk.s] and tk.s ~= 'return') then
			local j, d = i, 0
			while j <= #s do
				local v = s[j].s
				if v == '(' or v == '[' or v == '{' then
					d = d + 1
				elseif v == ')' or v == ']' or v == '}' then
					d = d - 1
				end
				if d == 0 and v == ';' then
					break
				end
				if d < 0 then
					break
				end
				j = j + 1
			end
			if j <= #s and s[j].s == ';' then
				local is_return = tk.s == 'return'
				local a = is_return and i + 1 or i
				local list = a <= j - 1 and parts(s, a, j - 1)
				local stmts
				if list and #list > 1 then
					stmts = {}
					for k, p in ipairs(list) do
						local body = text(s, p[1], p[2])
						if is_return and k == #list then
							stmts[#stmts + 1] = 'return ' .. body .. ';'
						else
							stmts[#stmts + 1] = body .. ';'
						end
					end
				elseif is_return and s[a] and s[a].s == '(' and s[a + 1] and s[a + 1].s == 'void'
				       and s[a + 2] and s[a + 2].s == ')' then
					-- return (void)(expr);  ->  expr; return;
					local inner_a, inner_b = a + 3, j - 1
					if s[inner_a] and s[inner_a].s == '(' and s[inner_b].s == ')' then
						inner_a, inner_b = inner_a + 1, inner_b - 1
					end
					local inner = parts(s, inner_a, inner_b)
					if inner then
						stmts = {}
						for _, p in ipairs(inner) do
							stmts[#stmts + 1] = text(s, p[1], p[2]) .. ';'
						end
						stmts[#stmts + 1] = 'return;'
					end
				end
				if stmts then
					local braced = not (not prev or prev.s == ';' or prev.s == '{' or prev.s == '}')
					local out = table.concat(stmts, ' ')
					if braced then
						out = '{ ' .. out .. ' }'
					end
					edits[#edits + 1] = { first = s[i], last = s[j], text = out }
					changed = changed + 1
				end
				i = j
			end
		end
		i = i + 1
	end
	if changed == 0 then
		return src, 0
	end
	local first, last = {}, {}
	for _, e in ipairs(edits) do
		first[e.first] = e
		last[e.last] = true
	end
	local out, skipping = {}, false
	for _, tk in ipairs(t) do
		local e = first[tk]
		if e then
			out[#out + 1] = e.text
			skipping = true
		end
		if not skipping then
			out[#out + 1] = tk.s
		end
		if skipping and last[tk] then
			skipping = false
		end
	end
	return table.concat(out), changed
end

for _, file in ipairs(arg) do
	local f = assert(io.open(file, 'rb'))
	local src = f:read('*a')
	f:close()
	local total = 0
	for _ = 1, 4 do
		local n
		src, n = process(src)
		total = total + n
		if n == 0 then
			break
		end
	end
	if total > 0 then
		f = assert(io.open(file, 'wb'))
		f:write(src)
		f:close()
		print(file .. ': ' .. total .. ' chains split')
	end
end
