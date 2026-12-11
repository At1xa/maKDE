/* Read-only host, socket, Mach-O UUID and install diagnostics for mak4 -s. */
#define _DARWIN_C_SOURCE
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <libkern/OSByteOrder.h>
#include <limits.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/un.h>
#include <unistd.h>

#include "diag.h"
#include "util.h"

#define ROOT_PING_MAGIC 0x4D345450u
#define MAX_LOAD_CMDS (1024u * 1024u)
#define MAX_PLIST_BYTES (64u * 1024u)
#define CMP_CHUNK 65536u
#define CSR_DISABLED_MASK 0x67u

extern int csr_get_active_config(uint32_t *config);

struct admitted_image {
	const char *name;
	const char *path;
	const char *sym;
	uint8_t uuid[16];
};

static const struct admitted_image admitted_images[6] = {
	{ "Dock",
	  "/System/Library/CoreServices/Dock.app/Contents/MacOS/Dock",
	  NULL,
	  { 0xc5, 0x39, 0x75, 0xb1, 0x29, 0x56, 0x3e, 0xd4, 0xb6, 0x99, 0xd4,
	    0xce, 0x2e, 0x6a, 0x60, 0x2c } },
	{ "ControlCenter",
	  "/System/Library/CoreServices/ControlCenter.app/Contents/MacOS/"
	  "ControlCenter",
	  NULL,
	  { 0x88, 0x52, 0x73, 0xcf, 0xc3, 0x96, 0x35, 0x70, 0x83, 0x4a, 0x4a,
	    0x40, 0x48, 0x45, 0x2f, 0xd9 } },
	{ "WindowServer",
	  "/System/Library/PrivateFrameworks/SkyLight.framework/Resources/"
	  "WindowServer",
	  NULL,
	  { 0x54, 0xcd, 0xc3, 0x1c, 0xf5, 0x4a, 0x38, 0xb0, 0x95, 0xbc, 0x80,
	    0xe4, 0x0c, 0x8d, 0x9d, 0x68 } },
	{ "SkyLight",
	  "/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight",
	  "SLSMainConnectionID",
	  { 0x1a, 0xd2, 0x6a, 0xfb, 0xb3, 0x13, 0x30, 0x86, 0x95, 0xf0, 0x43,
	    0xfc, 0x18, 0xb8, 0xfb, 0xca } },
	{ "AppKit",
	  "/System/Library/Frameworks/AppKit.framework/AppKit",
	  "NSApp",
	  { 0x84, 0xd3, 0x42, 0x9a, 0x07, 0x5d, 0x36, 0x6d, 0x95, 0xd1, 0x36,
	    0xb2, 0xd4, 0x4e, 0x8b, 0x5d } },
	{ "QuartzCore",
	  "/System/Library/Frameworks/QuartzCore.framework/QuartzCore",
	  "CATransform3DIdentity",
	  { 0x65, 0x64, 0xb2, 0x06, 0x08, 0x13, 0x35, 0xd3, 0xbd, 0xb4, 0x91,
	    0xa2, 0x7b, 0x73, 0x41, 0x90 } },
};

static int
full_io(int fd, void *buf, size_t len, int is_write)
{
	unsigned char *p = buf;
	ssize_t n;

	while (len > 0) {
		errno = 0;
		n = is_write ? write(fd, p, len) : read(fd, p, len);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			return -1;
		p += (size_t)n;
		len -= (size_t)n;
	}
	return 0;
}

static int
pread_all(int fd, void *buf, size_t len, off_t off)
{
	unsigned char *p = buf;
	ssize_t n;

	while (len > 0) {
		n = pread(fd, p, len, off);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			return -1;
		p += (size_t)n;
		off += n;
		len -= (size_t)n;
	}
	return 0;
}

static ssize_t
read_chunk(int fd, unsigned char *buf, size_t cap)
{
	size_t got = 0;
	ssize_t n;

	while (got < cap) {
		n = read(fd, buf + got, cap - got);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			break;
		got += (size_t)n;
	}
	return (ssize_t)got;
}

static int
sysctl_str(const char *name, char *buf, size_t cap)
{
	size_t len = cap;

	if (!buf || !cap)
		return 0;
	buf[0] = '\0';
	if (sysctlbyname(name, buf, &len, NULL, 0) < 0 || !len)
		return 0;
	buf[cap - 1] = '\0';
	return 1;
}

static int
is_arm64e_slice(uint32_t cputype, uint32_t cpusubtype)
{
	return cputype == (uint32_t)CPU_TYPE_ARM64 &&
	       (cpusubtype & ~(uint32_t)CPU_SUBTYPE_MASK) ==
	               (uint32_t)CPU_SUBTYPE_ARM64E;
}

static int
find_macho_slice(int fd, uint64_t fsize, uint64_t *off_out, uint64_t *sz_out)
{
	uint32_t head[2], magic, nfat, i;

	if (fsize < sizeof(struct mach_header_64) ||
	    pread_all(fd, head, sizeof(head), 0) < 0)
		return 0;
	magic = head[0];
	if (magic == MH_MAGIC_64) {
		*off_out = 0;
		*sz_out = fsize;
		return 1;
	}
	if (magic == FAT_MAGIC || magic == FAT_CIGAM) {
		struct fat_arch arch;

		nfat = OSSwapBigToHostInt32(head[1]);
		if (nfat > 64)
			nfat = 64;
		for (i = 0; i < nfat; i++) {
			off_t pos = (off_t)(sizeof(struct fat_header) +
			                    (size_t)i * sizeof(arch));
			uint32_t ct, st, off, sz;

			if ((uint64_t)pos + sizeof(arch) > fsize ||
			    pread_all(fd, &arch, sizeof(arch), pos) < 0)
				return 0;
			ct = OSSwapBigToHostInt32((uint32_t)arch.cputype);
			st = OSSwapBigToHostInt32((uint32_t)arch.cpusubtype);
			off = OSSwapBigToHostInt32(arch.offset);
			sz = OSSwapBigToHostInt32(arch.size);
			if (is_arm64e_slice(ct, st)) {
				if ((uint64_t)off > fsize ||
				    (uint64_t)sz > fsize - (uint64_t)off)
					return 0;
				*off_out = off;
				*sz_out = sz;
				return 1;
			}
		}
		return 0;
	}
	if (magic == FAT_MAGIC_64 || magic == FAT_CIGAM_64) {
		struct fat_arch_64 arch64;

		nfat = OSSwapBigToHostInt32(head[1]);
		if (nfat > 64)
			nfat = 64;
		for (i = 0; i < nfat; i++) {
			off_t pos = (off_t)(sizeof(struct fat_header) +
			                    (size_t)i * sizeof(arch64));
			uint32_t ct, st;
			uint64_t off, sz;

			if ((uint64_t)pos + sizeof(arch64) > fsize ||
			    pread_all(fd, &arch64, sizeof(arch64), pos) < 0)
				return 0;
			ct = OSSwapBigToHostInt32((uint32_t)arch64.cputype);
			st = OSSwapBigToHostInt32((uint32_t)arch64.cpusubtype);
			off = OSSwapBigToHostInt64(arch64.offset);
			sz = OSSwapBigToHostInt64(arch64.size);
			if (is_arm64e_slice(ct, st)) {
				if (off > fsize || sz > fsize - off)
					return 0;
				*off_out = off;
				*sz_out = sz;
				return 1;
			}
		}
	}
	return 0;
}

static int
loaded_image_uuid(const char *path, const char *sym, uint8_t out[16])
{
	void *handle, *addr;
	Dl_info info;
	const struct mach_header_64 *hdr;

	handle = dlopen(path, RTLD_LAZY);
	if (!handle)
		return 0;
	addr = dlsym(handle, sym);
	if (!addr || !dladdr(addr, &info) || !info.dli_fbase)
		return 0;
	hdr = info.dli_fbase;
	return mak4_diag_macho_uuid(
		hdr, sizeof(*hdr) + (size_t)hdr->sizeofcmds, out);
}

pid_t
mak4_diag_exe_pid(const char *path)
{
	struct kinfo_proc *ls;
	char pb[4096];
	size_t i, n = 0;
	pid_t best = 0, cp;

	if (!path || !*path)
		return 0;
	ls = mak4_processes(&n);
	for (i = 0; i < n; i++) {
		cp = ls[i].kp_proc.p_pid;
		if (cp > 0 && (!best || cp < best) &&
		    mak4_proc_path(cp, pb, sizeof(pb)) && !strcmp(pb, path))
			best = cp;
	}
	free(ls);
	return best;
}

int
mak4_diag_ping_root(const char *sock_path, char *err, size_t err_sz)
{
	struct sockaddr_un sa;
	struct timeval tv = { 2, 0 };
	uint8_t req[8], rep[8];
	int s, one = 1, kr;

	if (err && err_sz)
		err[0] = '\0';
	if (!sock_path || !*sock_path ||
	    strlen(sock_path) >= sizeof(sa.sun_path)) {
		if (err && err_sz)
			snprintf(err, err_sz, "invalid root socket path");
		return -1;
	}
	memset(&sa, 0, sizeof(sa));
	sa.sun_family = AF_UNIX;
	strcpy(sa.sun_path, sock_path);
	if ((s = socket(AF_UNIX, SOCK_STREAM, 0)) < 0) {
		if (err && err_sz)
			snprintf(err, err_sz, "root socket %s: %s", sock_path,
			         strerror(errno));
		return -1;
	}
	setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
	setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	while (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		if (errno == EINTR)
			continue;
		if (err && err_sz)
			snprintf(err, err_sz, "root socket %s: %s", sock_path,
			         strerror(errno));
		close(s);
		return -1;
	}
	req[0] = (uint8_t)(ROOT_PING_MAGIC & 0xffu);
	req[1] = (uint8_t)((ROOT_PING_MAGIC >> 8) & 0xffu);
	req[2] = (uint8_t)((ROOT_PING_MAGIC >> 16) & 0xffu);
	req[3] = (uint8_t)((ROOT_PING_MAGIC >> 24) & 0xffu);
	req[4] = req[5] = req[6] = req[7] = 0;
	if (full_io(s, req, sizeof(req), 1) < 0 ||
	    full_io(s, rep, sizeof(rep), 0) < 0) {
		if (err && err_sz)
			snprintf(err, err_sz, "root socket %s: %s", sock_path,
			         errno ? strerror(errno) :
			                 "closed connection");
		close(s);
		return -1;
	}
	close(s);
	kr = (int)((uint32_t)rep[0] | ((uint32_t)rep[1] << 8) |
	           ((uint32_t)rep[2] << 16) | ((uint32_t)rep[3] << 24));
	if (kr != 0) {
		if (err && err_sz)
			snprintf(err, err_sz, "root socket %s: bad reply (%d)",
			         sock_path, kr);
		return -1;
	}
	return 0;
}

int
mak4_diag_binary_drift(const char *self_path, const char *build_path)
{
	struct stat sa, sb;
	unsigned char *ba = NULL, *bb = NULL;
	int fa = -1, fb = -1, res = MAK4_DRIFT_NONE;
	ssize_t na, nb;

	if (!self_path || !*self_path || !build_path || !*build_path)
		return MAK4_DRIFT_NONE;
	if (stat(build_path, &sb) < 0 || !S_ISREG(sb.st_mode))
		return MAK4_DRIFT_NONE;
	if (stat(self_path, &sa) < 0 || !S_ISREG(sa.st_mode))
		return MAK4_DRIFT_NONE;
	if (sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino)
		return MAK4_DRIFT_MATCH;
	if (sa.st_size != sb.st_size)
		return MAK4_DRIFT_DIFF;
	fa = open(self_path, O_RDONLY | O_CLOEXEC);
	fb = open(build_path, O_RDONLY | O_CLOEXEC);
	if (fa < 0 || fb < 0)
		goto out;
	ba = malloc(CMP_CHUNK);
	bb = malloc(CMP_CHUNK);
	if (!ba || !bb)
		goto out;
	res = MAK4_DRIFT_MATCH;
	for (;;) {
		na = read_chunk(fa, ba, CMP_CHUNK);
		nb = read_chunk(fb, bb, CMP_CHUNK);
		if (na < 0 || nb < 0) {
			res = MAK4_DRIFT_NONE;
			break;
		}
		if (na != nb || (na > 0 && memcmp(ba, bb, (size_t)na) != 0)) {
			res = MAK4_DRIFT_DIFF;
			break;
		}
		if (na == 0)
			break;
	}
out:
	free(ba);
	free(bb);
	if (fa >= 0)
		close(fa);
	if (fb >= 0)
		close(fb);
	return res;
}

int
mak4_diag_bootarg_has(const char *args, const char *token)
{
	const char *p, *start;
	size_t tlen;

	if (!args || !token || !*token)
		return 0;
	tlen = strlen(token);
	p = args;
	while (*p) {
		while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
			p++;
		start = p;
		while (*p && *p != ' ' && *p != '\t' && *p != '\n' &&
		       *p != '\r')
			p++;
		if ((size_t)(p - start) == tlen && !memcmp(start, token, tlen))
			return 1;
	}
	return 0;
}

void
mak4_diag_format_uuid(const uint8_t uuid[16], char out[37])
{
	snprintf(out, 37,
	         "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-"
	         "%02X%02X%02X%02X%02X%02X",
	         uuid[0], uuid[1], uuid[2], uuid[3], uuid[4], uuid[5], uuid[6],
	         uuid[7], uuid[8], uuid[9], uuid[10], uuid[11], uuid[12],
	         uuid[13], uuid[14], uuid[15]);
}

int
mak4_diag_macho_uuid(const void *image, size_t size, uint8_t out[16])
{
	struct mach_header_64 header;
	struct load_command command;
	struct uuid_command uuid;
	const unsigned char *cursor = image;
	uint8_t tmp[16];
	size_t remaining;
	uint32_t i;
	int found = 0;

	if (!image || !out || size < sizeof(header))
		return 0;
	memcpy(&header, cursor, sizeof(header));
	if (header.magic != MH_MAGIC_64 ||
	    header.sizeofcmds > size - sizeof(header))
		return 0;
	cursor += sizeof(header);
	remaining = header.sizeofcmds;
	for (i = 0; i < header.ncmds; i++) {
		if (remaining < sizeof(command))
			return 0;
		memcpy(&command, cursor, sizeof(command));
		if (command.cmdsize < sizeof(command) ||
		    command.cmdsize > remaining || command.cmdsize % 8)
			return 0;
		if (command.cmd == LC_UUID) {
			if (found || command.cmdsize != sizeof(uuid))
				return 0;
			memcpy(&uuid, cursor, sizeof(uuid));
			memcpy(tmp, uuid.uuid, sizeof(tmp));
			found = 1;
		}
		cursor += command.cmdsize;
		remaining -= command.cmdsize;
	}
	if (!found || remaining != 0)
		return 0;
	memcpy(out, tmp, sizeof(tmp));
	return 1;
}

int
mak4_diag_file_uuid(const char *path, uint8_t out[16])
{
	struct stat st;
	struct mach_header_64 hdr;
	unsigned char *buf = NULL;
	uint64_t fsize, off = 0, ssz = 0;
	size_t total;
	int fd, ok = 0;

	if (!path || !*path || !out)
		return 0;
	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
		return 0;
	if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || st.st_size <= 0)
		goto out;
	fsize = (uint64_t)st.st_size;
	if (!find_macho_slice(fd, fsize, &off, &ssz) || ssz < sizeof(hdr) ||
	    pread_all(fd, &hdr, sizeof(hdr), (off_t)off) < 0)
		goto out;
	if (hdr.magic != MH_MAGIC_64 || hdr.sizeofcmds > MAX_LOAD_CMDS ||
	    hdr.sizeofcmds > ssz - sizeof(hdr))
		goto out;
	total = sizeof(hdr) + (size_t)hdr.sizeofcmds;
	if (!(buf = malloc(total)))
		goto out;
	if (pread_all(fd, buf, total, (off_t)off) == 0)
		ok = mak4_diag_macho_uuid(buf, total, out);
out:
	free(buf);
	close(fd);
	return ok;
}

int
mak4_diag_libval_disabled(const char *plist_path)
{
	struct stat st;
	unsigned char *buf = NULL;
	CFDataRef data = NULL;
	CFPropertyListRef plist = NULL;
	CFTypeRef val;
	int fd = -1, res = 0, num = 0;

	if (!plist_path || !*plist_path)
		return 0;
	if ((fd = open(plist_path, O_RDONLY | O_CLOEXEC)) < 0)
		return 0;
	if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
	    (uint64_t)st.st_size > MAX_PLIST_BYTES)
		goto out;
	if (!(buf = malloc((size_t)st.st_size)))
		goto out;
	if (pread_all(fd, buf, (size_t)st.st_size, 0) < 0)
		goto out;
	data = CFDataCreate(kCFAllocatorDefault, buf, (CFIndex)st.st_size);
	if (!data)
		goto out;
	plist = CFPropertyListCreateWithData(kCFAllocatorDefault, data,
	                                     kCFPropertyListImmutable, NULL,
	                                     NULL);
	if (!plist || CFGetTypeID(plist) != CFDictionaryGetTypeID())
		goto out;
	val = CFDictionaryGetValue((CFDictionaryRef)plist,
	                           CFSTR("DisableLibraryValidation"));
	if (!val)
		goto out;
	if (CFGetTypeID(val) == CFBooleanGetTypeID())
		res = CFBooleanGetValue((CFBooleanRef)val) ? 1 : 0;
	else if (CFGetTypeID(val) == CFNumberGetTypeID() &&
	         CFNumberGetValue((CFNumberRef)val, kCFNumberIntType, &num))
		res = num != 0;
out:
	if (plist)
		CFRelease(plist);
	if (data)
		CFRelease(data);
	free(buf);
	if (fd >= 0)
		close(fd);
	return res;
}

void
mak4_diag_print_verbose(const char *self_path, const char *build_path)
{
	char ver[64], bld[64], bootargs[1024], sip[32], ustr[37];
	uint32_t csr = 0;
	uint8_t actual[16];
	size_t i;
	int arm64e_abi, libval, drift, ok;

	if (!sysctl_str("kern.osproductversion", ver, sizeof(ver)))
		snprintf(ver, sizeof(ver), "unknown");
	if (!sysctl_str("kern.osversion", bld, sizeof(bld)))
		snprintf(bld, sizeof(bld), "unknown");
	if (csr_get_active_config(&csr) != 0)
		snprintf(sip, sizeof(sip), "unknown");
	else if (csr == 0)
		snprintf(sip, sizeof(sip), "enabled");
	else if ((csr & CSR_DISABLED_MASK) == CSR_DISABLED_MASK)
		snprintf(sip, sizeof(sip), "disabled");
	else
		snprintf(sip, sizeof(sip), "custom(0x%x)", csr);
	sysctl_str("kern.bootargs", bootargs, sizeof(bootargs));
	arm64e_abi = mak4_diag_bootarg_has(bootargs, "-arm64e_preview_abi");
	libval = mak4_diag_libval_disabled(
		"/Library/Preferences/com.apple.security.libraryvalidation."
		"plist");
	printf("host: macOS %s (%s), SIP %s, -arm64e_preview_abi %s, "
	       "DisableLibraryValidation %s\n",
	       ver, bld, sip, arm64e_abi ? "on" : "off",
	       libval ? "on" : "off");

	fputs("admitted: ", stdout);
	for (i = 0; i < sizeof(admitted_images) / sizeof(*admitted_images);
	     i++) {
		const struct admitted_image *im = &admitted_images[i];

		if (i > 0)
			fputs(", ", stdout);
		ok = im->sym ? loaded_image_uuid(im->path, im->sym, actual) :
		               mak4_diag_file_uuid(im->path, actual);
		if (!ok) {
			printf("%s MISMATCH unavailable", im->name);
		} else if (!memcmp(actual, im->uuid, sizeof(actual))) {
			printf("%s OK", im->name);
		} else {
			mak4_diag_format_uuid(actual, ustr);
			printf("%s MISMATCH %s", im->name, ustr);
		}
	}
	putchar('\n');

	drift = mak4_diag_binary_drift(self_path, build_path);
	if (drift == MAK4_DRIFT_MATCH)
		printf("install: %s (matches ./build)\n",
		       self_path ? self_path : "unknown");
	else if (drift == MAK4_DRIFT_DIFF)
		printf("install: %s (differs from ./build)\n",
		       self_path ? self_path : "unknown");
	else
		printf("install: %s\n", self_path ? self_path : "unknown");
}
