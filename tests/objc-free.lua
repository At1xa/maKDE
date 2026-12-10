local proc = dofile((debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.') .. '/../scripts/proc.lua')
assert(#arg > 0, 'no converted runtime objects checked')
for _, path in ipairs(arg) do
	assert(path:match('^build/[%w-]+%.o$'), 'invalid object path')
	local r = proc.run({'/usr/bin/otool', '-l', path}, {merge_err = true})
	local output = r.out
	assert(r.ok and output:find('Load command 0', 1, true),
	    'cannot inspect runtime object: ' .. path .. '\n' .. output)
	assert(not output:find('__objc', 1, true),
	    'runtime object has Objective-C metadata: ' .. path)
end
print('PASS: ' .. #arg .. ' converted runtime objects have no Objective-C metadata')
