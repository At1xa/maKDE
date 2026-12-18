local ffi = require('ffi')

ffi.cdef[[
int open(const char *, int, ...);
long pread(int, void *, size_t, int64_t);
int64_t lseek(int, int64_t, int);
int close(int);
struct mkd_mach_header_64 {
	uint32_t magic, cputype, cpusubtype, filetype;
	uint32_t ncmds, sizeofcmds, flags, reserved;
};
struct mkd_load_command {
	uint32_t cmd, cmdsize;
};
struct mkd_segment_command_64 {
	uint32_t cmd, cmdsize;
	char segname[16];
	uint64_t vmaddr, vmsize, fileoff, filesize;
	uint32_t maxprot, initprot, nsects, flags;
};
struct mkd_section_64 {
	char sectname[16], segname[16];
	uint64_t addr, size;
	uint32_t offset, align, reloff, nreloc, flags, r1, r2, r3;
};
]]

local C = ffi.C
local MH_MAGIC_64 = 0xfeedfacf
local FAT_MAGIC = 0xcafebabe
local FAT_MAGIC_64 = 0xcafebabf
local LC_SEGMENT_64 = 0x19
local HDR_SZ = ffi.sizeof('struct mkd_mach_header_64')
local LC_SZ = ffi.sizeof('struct mkd_load_command')
local SEG_SZ = ffi.sizeof('struct mkd_segment_command_64')
local SEC_SZ = ffi.sizeof('struct mkd_section_64')
local BUF_SZ = 4096
local scratch = ffi.new('uint8_t[?]', BUF_SZ)
local slice_buf = ffi.new('uint8_t[?]', BUF_SZ)

local function be32(p, off)
	return p[off] * 0x1000000 + p[off + 1] * 0x10000 +
	    p[off + 2] * 0x100 + p[off + 3]
end

local function be64(p, off)
	return be32(p, off) * 4294967296 + be32(p, off + 4)
end

local function pread_full(fd, dst, n, off, path)
	local got = 0
	while got < n do
		local r = tonumber(C.pread(fd, dst + got, n - got, off + got))
		assert(r > 0, 'truncated runtime object: ' .. path)
		got = got + r
	end
end

local function cstr16(arr)
	local s = ffi.string(arr, 16)
	local nul = s:find('\0', 1, true)
	return nul and s:sub(1, nul - 1) or s
end

local function check_slice(path, fd, off, base, got, max_len)
	assert(got >= HDR_SZ, 'cannot inspect runtime object: ' .. path)
	local hdr = ffi.cast('const struct mkd_mach_header_64 *', base)
	assert(tonumber(hdr.magic) == MH_MAGIC_64,
	    'not a 64-bit Mach-O object: ' .. path)
	local ncmds = tonumber(hdr.ncmds)
	local sizeofcmds = tonumber(hdr.sizeofcmds)
	local limit = HDR_SZ + sizeofcmds
	assert(ncmds > 0 and (not max_len or limit <= max_len),
	    'cannot inspect runtime object: ' .. path)
	local buf
	if limit > got then
		assert(got == BUF_SZ, 'truncated runtime object: ' .. path)
		buf = ffi.new('uint8_t[?]', limit)
		pread_full(fd, buf, limit, off, path)
		base = buf
	end
	local pos = HDR_SZ
	for _ = 1, ncmds do
		assert(pos + LC_SZ <= limit,
		    'truncated load command: ' .. path)
		local lc = ffi.cast('const struct mkd_load_command *',
		    base + pos)
		local cmdsize = tonumber(lc.cmdsize)
		assert(cmdsize >= LC_SZ and pos + cmdsize <= limit,
		    'invalid load command size: ' .. path)
		if tonumber(lc.cmd) == LC_SEGMENT_64 then
			assert(cmdsize >= SEG_SZ,
			    'truncated segment command: ' .. path)
			local seg = ffi.cast(
			    'const struct mkd_segment_command_64 *',
			    base + pos)
			local gname = cstr16(seg.segname)
			assert(not gname:find('__objc', 1, true),
			    'runtime object has Objective-C metadata: ' ..
			    path .. ' (' .. gname .. ')')
			local nsects = tonumber(seg.nsects)
			assert(SEG_SZ + nsects * SEC_SZ <= cmdsize,
			    'truncated sections: ' .. path)
			for j = 0, nsects - 1 do
				local sec = ffi.cast(
				    'const struct mkd_section_64 *',
				    base + pos + SEG_SZ + j * SEC_SZ)
				local sname = cstr16(sec.sectname)
				local sgname = cstr16(sec.segname)
				assert(not sname:find('__objc', 1, true) and
				    not sgname:find('__objc', 1, true),
				    'runtime object has Objective-C ' ..
				    'metadata: ' .. path .. ' (' ..
				    sgname .. ',' .. sname .. ')')
			end
		end
		pos = pos + cmdsize
	end
end

local function check_file(path)
	local fd = C.open(path, 0)
	assert(fd >= 0, 'cannot inspect runtime object: ' .. path)
	local n = tonumber(C.pread(fd, scratch, BUF_SZ, 0))
	assert(n >= 8, 'cannot inspect runtime object: ' .. path)
	local magic_be = be32(scratch, 0)
	if magic_be == FAT_MAGIC or magic_be == FAT_MAGIC_64 then
		local len = tonumber(C.lseek(fd, 0, 2))
		local narch = be32(scratch, 4)
		local esz = magic_be == FAT_MAGIC and 20 or 32
		local tbl_end = 8 + narch * esz
		assert(len >= tbl_end and narch > 0,
		    'invalid universal header: ' .. path)
		local tp = scratch + 8
		local tbuf
		if tbl_end > n then
			tbuf = ffi.new('uint8_t[?]', narch * esz)
			pread_full(fd, tbuf, narch * esz, 8, path)
			tp = tbuf
		end
		for i = 0, narch - 1 do
			local e = i * esz
			local off, sz
			if magic_be == FAT_MAGIC then
				off, sz = be32(tp, e + 8), be32(tp, e + 12)
			else
				off, sz = be64(tp, e + 8), be64(tp, e + 16)
			end
			assert(off >= 8 and off + sz <= len,
			    'truncated universal slice: ' .. path)
			local want = sz < BUF_SZ and sz or BUF_SZ
			pread_full(fd, slice_buf, want, off, path)
			check_slice(path, fd, off, slice_buf, want, sz)
		end
	else
		check_slice(path, fd, 0, scratch, n, nil)
	end
	C.close(fd)
end

assert(#arg > 0, 'no converted runtime objects checked')
for _, path in ipairs(arg) do
	check_file(path)
end
print('PASS: ' .. #arg ..
    ' converted runtime objects have no Objective-C metadata')
