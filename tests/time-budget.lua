local ffi = require('ffi')
ffi.cdef[[
extern char **environ;
uint64_t mach_absolute_time(void);
struct test_timebase { uint32_t numer, denom; };
int mach_timebase_info(struct test_timebase *);
int posix_spawnp(int *, const char *, const void *, const void *, char *const[], char *const[]);
int waitpid(int, int *, int);
]]
local limit = assert(tonumber(arg[1]), 'usage: time-budget SECONDS LABEL -- COMMAND [ARG ...] [:: COMMAND [ARG ...]]')
assert(limit > 0 and limit < math.huge and arg[2] and arg[3] == '--' and arg[4], 'invalid time budget')
local base = ffi.new('struct test_timebase')
assert(ffi.C.mach_timebase_info(base) == 0)
local cmds, cur = {}, {}
for i = 4, #arg do
	if arg[i] == '::' then
		assert(#cur > 0, 'empty command before ::')
		cmds[#cmds + 1] = cur
		cur = {}
	else
		cur[#cur + 1] = arg[i]
	end
end
assert(#cur > 0, 'empty command after ::')
cmds[#cmds + 1] = cur
local pids, refs = {}, {}
local start = ffi.C.mach_absolute_time()
for c = 1, #cmds do
	local cmd = cmds[c]
	local argv = ffi.new('char *[?]', #cmd + 1)
	local crefs = {}
	for i = 1, #cmd do
		crefs[i] = ffi.new('char[?]', #cmd[i] + 1, cmd[i])
		argv[i - 1] = crefs[i]
	end
	refs[c] = { crefs, argv }
	local pid = ffi.new('int[1]')
	-- Preserve make's inherited jobserver descriptors through the timing wrapper.
	assert(ffi.C.posix_spawnp(pid, argv[0], nil, nil, argv, ffi.C.environ) == 0, 'cannot start timed test')
	pids[c] = pid[0]
end
assert(refs)
local code, status = 0, ffi.new('int[1]')
for c = 1, #pids do
	while ffi.C.waitpid(pids[c], status, 0) < 0 do assert(ffi.errno() == 4) end
	local s = status[0]
	local rc = bit.band(s, 0x7f) == 0 and bit.rshift(bit.band(s, 0xff00), 8) or 128 + bit.band(s, 0x7f)
	if rc ~= 0 and code == 0 then code = rc end
end
local elapsed = tonumber(ffi.C.mach_absolute_time() - start) * base.numer / base.denom / 1e9
local within = elapsed <= limit
io.stderr:write(('%s: %s %.3fs / %.3fs%s\n'):format(code == 0 and within and 'PASS' or 'FAIL', arg[2], elapsed, limit, within and '' or ' exceeded'))
-- Wait for the test's cleanup even after its budget has elapsed.
os.exit(code ~= 0 and code or within and 0 or 1)
