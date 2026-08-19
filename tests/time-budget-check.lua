package.path = 'src/?.lua;' .. package.path
local proc = require('proc')
local function run(limit, command)
 local args = {'luajit', 'tests/time-budget.lua', limit, 'fixture', '--'}
 for _, value in ipairs(command) do args[#args + 1] = value end
 return proc.capture(args, {stderr = 'stdout'})
end
local code, text = run('1', {'/usr/bin/true'})
assert(code == 0 and text:find('PASS: fixture', 1, true))
code, text = run('0.000000001', {'/usr/bin/true'})
assert(code ~= 0 and text:find('exceeded', 1, true))
code, text = run('1', {'luajit', '-e', 'os.exit(7)'})
assert(code == 7 and text:find('FAIL: fixture', 1, true))
print('PASS: time budget accepts completion, rejects elapsed excess and preserves test failure')
