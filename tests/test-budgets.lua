package.path = 'tests/?.lua;' .. package.path
local proc = require('proc')
local groups = arg[1] == 'live' and {
 {10, 'test-panel-reveal'},
 {20, 'test-live'},
} or {
 {5, 'test-runtime-unload'},
 {10, 'test-lifetimes', 'test-panel-preview'},
 {2, 'test-status-order-runtime', 'test-window-events'},
 {0.10, 'test-status-launch'},
}
assert(arg[1] == 'own' or arg[1] == 'live', 'expected own or live')
local failed = false
for _, group in ipairs(groups) do
 local targets = {}
 for i = 2, #group do targets[#targets + 1] = group[i] end
 local args = {'env', '-u', 'MAKEFLAGS', 'luajit', 'tests/time-budget.lua',
  tostring(group[1]), table.concat(targets, ' '), '--', 'make'}
 for _, target in ipairs(targets) do args[#args + 1] = target end
 args[#args + 1] = 'AUTO_INSTALL=0'
 if proc.run(args) ~= 0 then failed = true end
end
os.exit(failed and 1 or 0)
