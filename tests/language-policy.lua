#!/usr/bin/env luajit
local dir = debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.'
local proc = dofile(dir .. '/../scripts/proc.lua')

local root = assert(proc.realpath(dir .. '/..'))
local res = proc.run({ 'git', '-C', root, 'ls-files', '--cached', '--others', '--exclude-standard' })
assert(res.ok, 'git ls-files failed: ' .. res.err)

local banned_ext = {
	sh = true, bash = true, zsh = true, ksh = true, csh = true, tcsh = true, fish = true,
	rb = true, pl = true, pm = true, js = true, mjs = true, cjs = true, ts = true,
	swift = true, applescript = true, scpt = true, ['p' .. 'y'] = true,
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

local checked = 0
for rel in res.out:gmatch('[^\n]+') do
	if rel:sub(1, 7) ~= 'vendor/' and rel ~= 'tests/language-policy.lua' then
		local full = root .. '/' .. rel
		if proc.exists(full) and not proc.is_dir(full) and not proc.is_link(full) then
			checked = checked + 1
			local ext = rel:match('%.([^./]+)$')
			if ext and banned_ext[ext:lower()] and not rel:match('^Casks/[^/]+%.rb$') then
				fail(rel, 'disallowed file extension .' .. ext)
			end
			local data = proc.read_file(full)
			local first = data:match('^([^\n]*)') or ''
			if first:sub(1, 2) == '#!' then
				local interp = first:match('^#!%s*/usr/bin/env%s+(%S+)') or first:match('^#!%s*(%S+)') or ''
				local base = interp:match('([^/]+)$') or interp
				if base ~= 'luajit' then
					fail(rel, 'disallowed shebang: ' .. first)
				end
			end
			local top = rel:match('^([^/]+)/')
			if top == 'src' or top == 'tests' then
				local padded = '\n' .. data
				if padded:find('[^%w_]' .. k_popen .. '%s*%(') then
					fail(rel, 'uses ' .. k_popen .. '()')
				end
				if padded:find('[^%w_]' .. k_sys .. '%s*%(') then
					fail(rel, 'uses ' .. k_sys .. '()')
				end
				if data:find(k_shbang, 1, true) or data:find(k_bashbang, 1, true) then
					fail(rel, 'embeds shell shebang')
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
				if data:find('|%s*sed%s') or data:find('|%s*awk%s') or data:find('[%s;]bash%s') or data:find('[%s;]sh%s+tests/') then
					fail(rel, 'invokes shell pipeline or .sh test in Makefile')
				end
			end
		end
	end
end

if #failures > 0 then
	for _, msg in ipairs(failures) do io.stderr:write('FAIL: ', msg, '\n') end
	os.exit(1)
end
print('PASS: language policy clean across ' .. checked .. ' tracked/project files')
