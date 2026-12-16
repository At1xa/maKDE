local ffi = require('ffi')
ffi.cdef[[
extern char **environ;
uint64_t mach_absolute_time(void);
struct test_timebase { uint32_t numer, denom; };
int mach_timebase_info(struct test_timebase *);
int posix_spawnp(int *, const char *, const void *, const void *, char *const[], char *const[]);
int waitpid(int, int *, int);
]]
local limit = assert(tonumber(arg[1]), 'usage: time-budget SECONDS LABEL -- COMMAND [ARG ...]')
assert(limit > 0 and limit < math.huge and arg[2] and arg[3] == '--' and arg[4], 'invalid time budget')
local base = ffi.new('struct test_timebase')
assert(ffi.C.mach_timebase_info(base) == 0)
local refs, args = {}, ffi.new('char *[?]', #arg - 2)
for i = 4, #arg do
 refs[#refs + 1] = ffi.new('char[?]', #arg[i] + 1, arg[i])
 args[i - 4] = refs[#refs]
end
local pid, status = ffi.new('int[1]'), ffi.new('int[1]')
local start = ffi.C.mach_absolute_time()
-- Preserve make's inherited jobserver descriptors through the timing wrapper.
assert(ffi.C.posix_spawnp(pid, args[0], nil, nil, args, ffi.C.environ) == 0, 'cannot start timed test')
assert(refs)
while ffi.C.waitpid(pid[0], status, 0) < 0 do assert(ffi.errno() == 4) end
local s = status[0]
local code = bit.band(s, 0x7f) == 0 and bit.rshift(bit.band(s, 0xff00), 8) or 128 + bit.band(s, 0x7f)
local elapsed = tonumber(ffi.C.mach_absolute_time() - start) * base.numer / base.denom / 1e9
local within = elapsed <= limit
io.stderr:write(('%s: %s %.3fs / %.3fs%s\n'):format(code == 0 and within and 'PASS' or 'FAIL', arg[2], elapsed, limit, within and '' or ' exceeded'))
-- Wait for the test's cleanup even after its budget has elapsed.
os.exit(code ~= 0 and code or within and 0 or 1)
