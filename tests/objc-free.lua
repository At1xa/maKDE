assert(#arg > 0, 'no converted runtime objects checked')
for _, path in ipairs(arg) do
	assert(path:match('^build/[%w-]+%.o$'), 'invalid object path')
	local command = assert(io.popen('/usr/bin/otool -l ' .. path .. ' 2>&1'))
	local output = command:read('*a')
	local ok = command:close()
	assert(ok and output:find('Load command 0', 1, true),
	    'cannot inspect runtime object: ' .. path .. '\n' .. output)
	assert(not output:find('__objc', 1, true),
	    'runtime object has Objective-C metadata: ' .. path)
end
print('PASS: ' .. #arg .. ' converted runtime objects have no Objective-C metadata')
