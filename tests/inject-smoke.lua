local ffi = require('ffi')
local dir = debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.'
local proc = dofile(dir .. '/../scripts/proc.lua')
ffi.cdef[[int setenv(const char *, const char *, int);]]
local directory = proc.mkdtemp('/private/tmp/mkd-inject-test')
local root = proc.getcwd()
local marker = directory .. '/marker'
local child
local function run(args, expected)
 local want = expected or 0
 local r = proc.run(args)
 assert(r.code == want, table.concat(args, ' ') .. ': exit ' .. tostring(r.code) .. ' (expected ' .. want .. ')')
end
local function alive(h)
 return proc.kill(h.pid, 0)
end
local function read_opt(path)
 local f = io.open(path, 'rb')
 if not f then return nil end
 local s = f:read('*a')
 f:close()
 return s
end
local function untilReady(ready)
 local deadline = os.time() + 5
 while not ready() do
  assert(os.time() < deadline, 'fixture readiness timed out')
  proc.sleep_ms(1)
 end
end
local function test()
 assert(ffi.C.setenv('MKD_RECLAIMER', root .. '/build/mkd-reclaim', 1) == 0)
 assert(ffi.C.setenv('MKD_ROOT_SOCKET', directory .. '/no-broker.sock', 1) == 0)
 assert(ffi.C.setenv('MKD_BUILT', '1', 1) == 0)
 assert(ffi.C.setenv('MKD_INJECT_TIMEOUT_MS', '80', 1) == 0)
 assert(ffi.C.setenv('MKD_TEST_TEARDOWN_MS', '100', 1) == 0)
 assert(ffi.C.setenv('MKD_TEST_TIMEOUT_MS', '120', 1) == 0)
 assert(ffi.C.setenv('MKD_INJECT_TEST_MARKER', marker, 1) == 0)
 child = proc.spawn({'./build/inject-smoke-target'})
 local pid = tostring(child.pid)
 untilReady(function() return read_opt(marker .. '.ready') end)
 local library = root .. '/build/inject-smoke-runtime.dylib'
 run({'./build/mkd-inject', pid, library})
 assert(read_opt(marker) == 'loaded\n' and not read_opt(marker .. '.teardown'))
 assert(alive(child))
 run({'./build/mkd-inject', pid, library})
 assert(alive(child))
 local args = {'./build/mkd-inject', pid}
 for i = 1, 4 do args[#args + 1] = library end
 run(args); assert(alive(child))
 run({'cp', library, directory .. '/second.dylib'})
 run({'./build/mkd-inject', pid, library, directory .. '/second.dylib'})
 proc.write_file(directory .. '/invalid.dylib', 'not a Mach-O library\n')
 run({'./build/mkd-inject', pid, directory .. '/invalid.dylib'}, 1)
 assert(alive(child))
 run({'./build/mkd-inject'}, 2)
 run({'./build/mkd-inject', 'invalid', library}, 2)
 run({'./build/mkd-inject', pid, 'relative.dylib'}, 2)
 untilReady(function() return read_opt(marker .. '.teardown') end)
 proc.sleep_ms(5)
 run({'./build/inject-smoke-loader', pid, library})
 run({'./build/inject-smoke-loader', pid, library, '--offer'})
 -- The timeout loader derives the late-effect marker from this private image path.
 local private = directory .. '/runtime.dylib'
 run({'cp', library, private})
 run({'./build/inject-smoke-loader', pid, private, '--offer-timeout'})
 assert(alive(child))
 local port_stem = 'native-test-' .. pid
 local staged = directory .. '/' .. port_stem .. '.dylib'
 run({'cp', root .. '/build/dock-background.dylib', staged})
 run({'./build/mkd-inject', pid, staged})
 run({'./build/dock-call', 'org.makde.' .. port_stem, 'ping'})
 run({'./build/mkd-inject', pid, staged})
 assert(alive(child))
 run({'cp', 'build/menubar.dylib', directory .. '/menu.dylib'})
 run({'./build/mkd-inject', pid, directory .. '/menu.dylib'})
 proc.write_file(directory .. '/menu.request.tmp', 'test-1\nverify\n' .. directory .. '/menu-report\n')
 assert(os.rename(directory .. '/menu.request.tmp', directory .. '/menu.request'))
 untilReady(function() return read_opt(directory .. '/menu-report') end)
 assert(read_opt(directory .. '/menu-report.ack') ~= nil)
 assert(read_opt(directory .. '/menu-report') == 'ERROR: Unknown command: verify\n')
 assert(alive(child))
 run({'./build/inject-smoke-loader', pid, library, '--offer-exit'})
 print('PASS: native injection, offered rights, timeout/exit cleanup, runtime port, loader and file channel')
end
local ok, err = xpcall(test, debug.traceback)
if child then child:terminate(15); child:wait(); child:close() end
proc.rm_rf(directory)
assert(ok, err)
