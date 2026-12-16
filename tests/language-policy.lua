#!/usr/bin/env luajit
local dir = debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.'
local proc = dofile(dir .. '/../scripts/proc.lua')
local ctokens = dofile(dir .. '/../scripts/ctokens.lua')

local root = assert(proc.realpath(dir .. '/..'))
local res = proc.run({
	'git', '-C', root, 'ls-files', '--cached', '--others',
	'--exclude-standard',
})
assert(res.ok, 'git ls-files failed: ' .. res.err)

local banned_ext = {
	sh = true, bash = true, zsh = true, ksh = true, csh = true,
	tcsh = true, fish = true, rb = true, pl = true, pm = true,
	js = true, mjs = true, cjs = true, ts = true, swift = true,
	applescript = true, scpt = true, ['p' .. 'y'] = true,
}

local c_ext = { c = true, h = true, m = true }

local exec_fns = {
	execl = true, execlp = true, execle = true,
	execv = true, execvp = true, execvP = true, execve = true,
	fexecve = true, posix_spawn = true, posix_spawnp = true,
}

local path_exec_arg = {
	execlp = 1, execvp = 1, execvP = 1, posix_spawnp = 2,
}

local failures = {}
local function fail(path, reason)
	failures[#failures + 1] = path .. ': ' .. reason
end

local k_popen = 'po' .. 'pen'
local k_sys = 'sys' .. 'tem'
local k_iopopen = 'io.' .. 'popen'
local k_osexec = 'os.' .. 'execute'
local k_shbang = '#!/bin/' .. 'sh'
local k_bashbang = '#!/bin/' .. 'bash'
local k_binsh = '/bin/' .. 'sh'
local k_binbash = '/bin/' .. 'bash'

local c_prefilter = {
	k_popen, k_sys .. '(', k_sys .. ' ', 'execl', 'execv',
	'fexecve', 'posix_spawn', '/bin/',
}

local function is_member_access(tk, ts, te, data, i)
	if i <= 1 or tk[i - 1] ~= 'op' then
		return false
	end
	local b = data:byte(ts[i - 1])
	if b == 46 then
		return true
	end
	if b == 62 and i > 2 and tk[i - 2] == 'op' then
		return data:byte(ts[i - 2]) == 45
	end
	return false
end

local function check_c_source(rel, data)
	local hit = false
	for i = 1, #c_prefilter do
		if data:find(c_prefilter[i], 1, true) then
			hit = true
			break
		end
	end
	if not hit then
		return
	end
	local tk, ts, te, tv = {}, {}, {}, {}
	local n = 0
	ctokens.scan_code(data, function(k, s, e)
		if k == 'str' and n > 0 and tk[n] == 'str' and
		    data:byte(s) == 34 and data:byte(ts[n]) == 34 then
			local prev = tv[n] or data:sub(ts[n] + 1, te[n] - 1)
			tv[n] = prev .. data:sub(s + 1, e - 1)
			return
		end
		n = n + 1
		tk[n], ts[n], te[n] = k, s, e
	end)

	local has_popen, has_sys, has_shbang = false, false, false
	local direct_shell, exec_seen, shell_lit = false, nil, nil
	for i = 1, n do
		local k = tk[i]
		if k == 'str' then
			local v = tv[i]
			if not v and te[i] - ts[i] >= 1 and
			    data:byte(ts[i]) == 34 and
			    data:byte(te[i]) == 34 then
				v = data:sub(ts[i] + 1, te[i] - 1)
			end
			if v then
				if not has_shbang and
				    (v:find(k_shbang, 1, true) or
				    v:find(k_bashbang, 1, true)) then
					has_shbang = true
					fail(rel, 'embeds shell shebang')
				end
				if v == k_binsh or v == k_binbash then
					shell_lit = shell_lit or v
				end
			end
		elseif k == 'id' and i < n and tk[i + 1] == 'op' and
		    data:byte(ts[i + 1]) == 40 and
		    not is_member_access(tk, ts, te, data, i) then
			local len = te[i] - ts[i] + 1
			if len >= 5 and len <= 12 then
				local id = data:sub(ts[i], te[i])
				if id == k_popen and not has_popen then
					has_popen = true
					fail(rel, 'uses ' .. k_popen .. '()')
				elseif id == k_sys and not has_sys then
					has_sys = true
					fail(rel, 'uses ' .. k_sys .. '()')
				elseif exec_fns[id] then
					exec_seen = exec_seen or id
					local want_arg = path_exec_arg[id]
					local depth, arg_idx = 0, 1
					for j = i + 2, n do
						local ak = tk[j]
						if ak == 'op' then
							local ob =
							    data:byte(ts[j])
							if ob == 40 then
								depth =
								    depth + 1
							elseif ob == 41 then
								if depth == 0
								    then
									break
								end
								depth =
								    depth - 1
							elseif depth == 0 and
							    ob == 44 then
								arg_idx =
								    arg_idx + 1
							end
						elseif ak == 'str' then
							local v = tv[j]
							if not v and
							    te[j] - ts[j] >= 1
							    and
							    data:byte(ts[j]) ==
							    34 and
							    data:byte(te[j]) ==
							    34 then
								v = data:sub(
								    ts[j] + 1,
								    te[j] - 1)
							end
							local bare = want_arg
							    and depth == 0 and
							    arg_idx == want_arg
							    and (v == 'sh' or
							    v == 'bash')
							if v == k_binsh or
							    v == k_binbash or
							    bare then
								direct_shell =
								    true
								fail(rel, id ..
								    '() ' ..
								    'targets '
								    .. v)
								break
							end
						end
					end
				end
			end
		end
	end
	if exec_seen and shell_lit and not direct_shell then
		fail(rel, exec_seen .. '() targets ' .. shell_lit)
	end
end

local checked = 0
collectgarbage('stop')
for rel in res.out:gmatch('[^\n]+') do
	if rel:sub(1, 7) ~= 'vendor/' and
	    rel ~= 'tests/language-policy.lua' then
		local full = root .. '/' .. rel
		if proc.exists(full) and not proc.is_dir(full) and
		    not proc.is_link(full) then
			checked = checked + 1
			local ext = rel:match('%.([^./]+)$')
			local ext_l = ext and ext:lower() or nil
			if ext_l and banned_ext[ext_l] and
			    not rel:match('^Casks/[^/]+%.rb$') then
				fail(rel, 'disallowed file extension .' .. ext)
			end
			local top = rel:match('^([^/]+)/')
			local need_full = top == 'src' or top == 'tests' or
			    top == 'scripts' or rel == 'Makefile'
			local data
			if need_full then
				data = proc.read_file(full)
			else
				local f = assert(io.open(full, 'rb'))
				data = f:read(128) or ''
				f:close()
			end
			local first = data:match('^([^\n]*)') or ''
			if first:sub(1, 2) == '#!' then
				local interp =
				    first:match('^#!%s*/usr/bin/env%s+(%S+)')
				if not interp then
					interp = first:match('^#!%s*(%S+)') or
					    ''
				end
				local base = interp:match('([^/]+)$') or interp
				if base ~= 'luajit' then
					fail(rel, 'disallowed shebang: ' ..
					    first)
				end
			end
			if top == 'src' or top == 'tests' then
				if ext_l and c_ext[ext_l] then
					check_c_source(rel, data)
				else
					local padded = '\n' .. data
					if padded:find('[^%w_]' .. k_popen ..
					    '%s*%(') then
						fail(rel, 'uses ' .. k_popen ..
						    '()')
					end
					if padded:find('[^%w_]' .. k_sys ..
					    '%s*%(') then
						fail(rel, 'uses ' .. k_sys ..
						    '()')
					end
					if data:find(k_shbang, 1, true) or
					    data:find(k_bashbang, 1, true) then
						fail(rel,
						    'embeds shell shebang')
					end
				end
			end
			if top == 'scripts' or top == 'tests' then
				if data:find(k_iopopen, 1, true) then
					fail(rel, 'uses ' .. k_iopopen)
				end
				if data:find(k_osexec, 1, true) then
					fail(rel, 'uses ' .. k_osexec)
				end
			end
			if rel == 'Makefile' then
				if data:find('|%s*sed%s') or
				    data:find('|%s*awk%s') or
				    data:find('[%s;]bash%s') or
				    data:find('[%s;]sh%s+tests/') then
					fail(rel,
					    'invokes shell pipeline or ' ..
					    '.sh test in Makefile')
				end
			end
		end
	end
end

if #failures > 0 then
	for _, msg in ipairs(failures) do
		io.stderr:write('FAIL: ', msg, '\n')
	end
	os.exit(1)
end
print('PASS: language policy clean across ' .. checked ..
    ' tracked/project files')
