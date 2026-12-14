local dir = debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.'
local sp = dofile(dir .. '/../scripts/proc.lua')
local tp = dofile(dir .. '/proc.lua')

local r = sp.run({ '/usr/bin/true' })
assert(r.ok and r.code == 0, 'scripts/proc.lua /usr/bin/true failed')

r = sp.run({ '/usr/bin/false' })
assert(not r.ok and r.code == 1, 'scripts/proc.lua /usr/bin/false failed')

r = sp.run({ '/bin/echo', 'mak4-proc-ok' }, { capture_out = true })
assert(r.ok and r.code == 0 and r.out == 'mak4-proc-ok\n',
	'scripts/proc.lua capture_out failed')

r = sp.run({ '/bin/sleep', '5' }, { timeout_ms = 100 })
assert(not r.ok, 'scripts/proc.lua timeout_ms did not time out')

assert(tp.run({ '/usr/bin/true' }) == 0, 'tests/proc.lua /usr/bin/true failed')
assert(tp.run({ '/usr/bin/false' }) == 1, 'tests/proc.lua /usr/bin/false failed')

local code, out = tp.capture({ '/bin/echo', 'tp-ok' })
assert(code == 0 and out == 'tp-ok\n', 'tests/proc.lua capture failed')

local pid = tp.spawn({ '/usr/bin/true' })
assert(pid and pid > 0, 'tests/proc.lua spawn failed')
assert(tp.exited(pid, 2), 'tests/proc.lua exited failed')
assert(tp.wait(pid) == 0, 'tests/proc.lua wait failed')

print('PASS: scripts/proc.lua and tests/proc.lua verified')
