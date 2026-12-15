package.path = 'tests/?.lua;' .. package.path
local ffi, proc = require('ffi'), require('proc')
ffi.cdef[[char *mkdtemp(char *); char *getcwd(char *, size_t); int setenv(const char *, const char *, int);]]
local path = ffi.new('char[64]', '/private/tmp/mkd-inject-test.XXXXXX')
assert(ffi.C.mkdtemp(path) ~= nil)
local directory = ffi.string(path)
local cwd = ffi.new('char[4096]')
assert(ffi.C.getcwd(cwd, ffi.sizeof(cwd)) ~= nil)
local root = ffi.string(cwd)
local marker = directory .. '/marker'
local child
local function run(args, expected)
 local want = expected or 0
 local code = proc.run(args)
 assert(code == want, table.concat(args, ' ') .. ': exit ' .. code .. ' (expected ' .. want .. ')')
end
local function put(path, text)
 local file = assert(io.open(path, 'w')); assert(file:write(text)); assert(file:close())
end
local function read(path)
 local file = io.open(path)
 if not file then return nil end
 local text = file:read('*a'); file:close(); return text
end
local function untilReady(ready)
 local deadline = os.time() + 5
 while not ready() do
  assert(os.time() < deadline, 'fixture readiness timed out')
  proc.sleep(.001)
 end
end
local function test()
 assert(ffi.C.setenv('MKD_RECLAIMER', root .. '/build/mkd-reclaim', 1) == 0)
 assert(ffi.C.setenv('MKD_BUILT', '1', 1) == 0)
 assert(ffi.C.setenv('MKD_INJECT_TEST_MARKER', marker, 1) == 0)
 child = proc.spawn({'./build/inject-smoke-target'})
 untilReady(function() return read(marker .. '.ready') end)
 local library = root .. '/build/inject-smoke-runtime.dylib'
 run({'./build/mkd-inject', child, library})
 assert(read(marker) == 'loaded\n' and not read(marker .. '.teardown'))
 assert(proc.alive(child))
 run({'./build/mkd-inject', child, library})
 assert(proc.alive(child))
 run({'./build/inject-smoke-loader', child, library})
 run({'./build/inject-smoke-loader', child, library, '--offer'})
 -- The timeout loader derives the late-effect marker from this private image path.
 local private = directory .. '/runtime.dylib'
 run({'cp', library, private})
 run({'./build/inject-smoke-loader', child, private, '--offer-timeout'})
 assert(proc.alive(child))
 local args = {'./build/mkd-inject', child}
 for i = 1, 64 do args[#args + 1] = library end
 run(args); assert(proc.alive(child))
 run({'cp', library, directory .. '/second.dylib'})
 run({'./build/mkd-inject', child, library, directory .. '/second.dylib'})
 put(directory .. '/invalid.dylib', 'not a Mach-O library\n')
 run({'./build/mkd-inject', child, directory .. '/invalid.dylib'}, 1)
 assert(proc.alive(child))
 run({'./build/mkd-inject'}, 2)
 run({'./build/mkd-inject', 'invalid', library}, 2)
 run({'./build/mkd-inject', child, 'relative.dylib'}, 2)
 local state = directory .. '/state'
 local dylib = root .. '/build/dock-background.dylib'
 run({'./build/mkd-runtime', root, state, 'load', '--pid', child, '--dylib', dylib, 'native-test', '0'})
 local code, port = proc.capture({'./build/mkd-runtime', root, state, 'loaded', 'native-test', child})
 assert(code == 0); port = assert(port:match('(%S+)'))
 run({'./build/dock-call', port, 'ping'})
 run({'./build/mkd-runtime', root, state, 'load', '--pid', child, '--dylib', dylib, 'native-test', '0'})
 assert(proc.alive(child))
 run({'cp', 'build/menubar.dylib', directory .. '/menu.dylib'})
 run({'./build/mkd-inject', child, directory .. '/menu.dylib'})
 put(directory .. '/menu.request.tmp', 'test-1\nverify\n' .. directory .. '/menu-report\n')
 assert(os.rename(directory .. '/menu.request.tmp', directory .. '/menu.request'))
 untilReady(function() return read(directory .. '/menu-report') end)
 assert(read(directory .. '/menu-report.ack') ~= nil)
 assert(read(directory .. '/menu-report') == 'ERROR: Unknown command: verify\n')
 assert(proc.alive(child))
 run({'./build/inject-smoke-loader', child, library, '--offer-exit'})
 print('PASS: native injection, offered rights, timeout/exit cleanup, runtime port, loader and file channel')
end
local ok, err = xpcall(test, debug.traceback)
if child then proc.signal(child, 15); proc.wait(child) end
proc.run({'rm', '-rf', directory})
assert(ok, err)
