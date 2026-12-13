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
#define SLIB "/System/Library/"

extern int csr_get_active_config(uint32_t *config);

static const struct admitted_image {
	const char *name, *path, *sym;
	uint8_t uuid[16];
} admitted_images[6] = {
	{ "Dock",
	  SLIB "CoreServices/Dock.app/Contents/MacOS/Dock",
	  NULL,
	  { 0xc5, 0x39, 0x75, 0xb1, 0x29, 0x56, 0x3e, 0xd4, 0xb6, 0x99, 0xd4,
	    0xce, 0x2e, 0x6a, 0x60, 0x2c } },
	{ "ControlCenter",
	  SLIB "CoreServices/ControlCenter.app/Contents/MacOS/ControlCenter",
	  NULL,
	  { 0x88, 0x52, 0x73, 0xcf, 0xc3, 0x96, 0x35, 0x70, 0x83, 0x4a, 0x4a,
	    0x40, 0x48, 0x45, 0x2f, 0xd9 } },
	{ "WindowServer",
	  SLIB "PrivateFrameworks/SkyLight.framework/Resources/WindowServer",
	  NULL,
	  { 0x54, 0xcd, 0xc3, 0x1c, 0xf5, 0x4a, 0x38, 0xb0, 0x95, 0xbc, 0x80,
	    0xe4, 0x0c, 0x8d, 0x9d, 0x68 } },
	{ "SkyLight",
	  SLIB "PrivateFrameworks/SkyLight.framework/SkyLight",
	  "SLSMainConnectionID",
	  { 0x1a, 0xd2, 0x6a, 0xfb, 0xb3, 0x13, 0x30, 0x86, 0x95, 0xf0, 0x43,
	    0xfc, 0x18, 0xb8, 0xfb, 0xca } },
	{ "AppKit",
	  SLIB "Frameworks/AppKit.framework/AppKit",
	  "NSApp",
	  { 0x84, 0xd3, 0x42, 0x9a, 0x07, 0x5d, 0x36, 0x6d, 0x95, 0xd1, 0x36,
	    0xb2, 0xd4, 0x4e, 0x8b, 0x5d } },
	{ "QuartzCore",
	  SLIB "Frameworks/QuartzCore.framework/QuartzCore",
	  "CATransform3DIdentity",
	  { 0x65, 0x64, 0xb2, 0x06, 0x08, 0x13, 0x35, 0xd3, 0xbd, 0xb4, 0x91,
	    0xa2, 0x7b, 0x73, 0x41, 0x90 } },
};

static ssize_t
read_io(int fd, void *buf, size_t len, off_t off)
{
	unsigned char *p = buf;
	size_t got = 0;
	ssize_t n;

	while (got < len) {
		errno = 0;
		n = off < 0 ? read(fd, p + got, len - got) :
		              pread(fd, p + got, len - got, off + (off_t)got);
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
open_reg(const char *path, uint64_t *size)
{
	struct stat st;
	int fd;

	if (!path || !*path || (fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
		return -1;
	if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || st.st_size <= 0)
		return close(fd), -1;
	return *size = (uint64_t)st.st_size, fd;
}

static const char *
sysctl_str(const char *name, char *buf, size_t cap, const char *fb)
{
	size_t len = cap;

	buf[0] = '\0';
	if (sysctlbyname(name, buf, &len, NULL, 0) < 0 || !len)
		return fb;
	buf[cap - 1] = '\0';
	return buf;
}

static int
find_macho_slice(int fd, uint64_t fsize, uint64_t *off_out, uint64_t *sz_out)
{
	union {
		struct fat_arch a32;
		struct fat_arch_64 a64;
	} u;
	uint32_t head[2], magic, nfat, i, ct, st;
	uint64_t off, sz;
	size_t esz;
	int is64;

	if (fsize < sizeof(struct mach_header_64) ||
	    read_io(fd, head, sizeof(head), 0) != (ssize_t)sizeof(head))
		return 0;
	magic = head[0];
	if (magic == MH_MAGIC_64)
		return *off_out = 0, *sz_out = fsize, 1;
	is64 = magic == FAT_MAGIC_64 || magic == FAT_CIGAM_64;
	if (!is64 && magic != FAT_MAGIC && magic != FAT_CIGAM)
		return 0;
	esz = is64 ? sizeof(u.a64) : sizeof(u.a32);
	nfat = OSSwapBigToHostInt32(head[1]);
	if (nfat > 64)
		nfat = 64;
	for (i = 0; i < nfat; i++) {
		off_t pos =
			(off_t)(sizeof(struct fat_header) + (size_t)i * esz);

		if ((uint64_t)pos + esz > fsize ||
		    read_io(fd, &u, esz, pos) != (ssize_t)esz)
			return 0;
		ct = OSSwapBigToHostInt32(
			(uint32_t)(is64 ? u.a64.cputype : u.a32.cputype));
		st = OSSwapBigToHostInt32((uint32_t)(is64 ? u.a64.cpusubtype :
		                                            u.a32.cpusubtype));
		off = is64 ? OSSwapBigToHostInt64(u.a64.offset) :
		             OSSwapBigToHostInt32(u.a32.offset);
		sz = is64 ? OSSwapBigToHostInt64(u.a64.size) :
		            OSSwapBigToHostInt32(u.a32.size);
		if (ct == (uint32_t)CPU_TYPE_ARM64 &&
		    (st & ~(uint32_t)CPU_SUBTYPE_MASK) ==
		            (uint32_t)CPU_SUBTYPE_ARM64E)
			return off <= fsize && sz <= fsize - off ?
			               (*off_out = off, *sz_out = sz, 1) :
			               0;
	}
	return 0;
}

static int
loaded_image_uuid(const char *path, const char *sym, uint8_t out[16])
{
	void *handle, *addr;
	Dl_info info;
	const struct mach_header_64 *hdr;

	if (!(handle = dlopen(path, RTLD_LAZY)) ||
	    !(addr = dlsym(handle, sym)) || !dladdr(addr, &info) ||
	    !info.dli_fbase)
		return 0;
	hdr = info.dli_fbase;
	return mak4_diag_macho_uuid(
		hdr, sizeof(*hdr) + (size_t)hdr->sizeofcmds, out);
}

pid_t
mak4_diag_exe_pid(const char *path)
{
	return mak4_exe_pid(path);
}

int
mak4_diag_ping_root(const char *sock_path, char *err, size_t err_sz)
{
	struct sockaddr_un sa;
	struct timeval tv = { 2, 0 };
	uint32_t req[2] = { OSSwapHostToLittleInt32(ROOT_PING_MAGIC), 0 };
	uint32_t rep[2];
	const char *why;
	int s = -1, one = 1, kr;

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
	if ((s = socket(AF_UNIX, SOCK_STREAM, 0)) < 0)
		goto fail_errno;
	setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
	setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	while (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0)
		if (errno != EINTR)
			goto fail_errno;
	if (mak4_write_all(s, req, sizeof(req)) < 0 ||
	    read_io(s, rep, sizeof(rep), -1) != (ssize_t)sizeof(rep)) {
		why = errno ? strerror(errno) : "closed connection";
		goto fail;
	}
	close(s);
	if ((kr = (int)OSSwapLittleToHostInt32(rep[0])) != 0) {
		if (err && err_sz)
			snprintf(err, err_sz, "root socket %s: bad reply (%d)",
			         sock_path, kr);
		return -1;
	}
	return 0;
fail_errno:
	why = strerror(errno);
fail:
	if (err && err_sz)
		snprintf(err, err_sz, "root socket %s: %s", sock_path, why);
	if (s >= 0)
		close(s);
	return -1;
}

int
mak4_diag_binary_drift(const char *self_path, const char *build_path)
{
	struct stat sa, sb;
	unsigned char *buf = NULL;
	int fa = -1, fb = -1, res = MAK4_DRIFT_NONE;
	ssize_t na, nb;

	if (!self_path || !*self_path || !build_path || !*build_path ||
	    stat(build_path, &sb) < 0 || !S_ISREG(sb.st_mode) ||
	    stat(self_path, &sa) < 0 || !S_ISREG(sa.st_mode))
		return MAK4_DRIFT_NONE;
	if (sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino)
		return MAK4_DRIFT_MATCH;
	if (sa.st_size != sb.st_size)
		return MAK4_DRIFT_DIFF;
	if ((fa = open(self_path, O_RDONLY | O_CLOEXEC)) < 0 ||
	    (fb = open(build_path, O_RDONLY | O_CLOEXEC)) < 0 ||
	    !(buf = malloc(CMP_CHUNK * 2)))
		goto out;
	res = MAK4_DRIFT_MATCH;
	for (;;) {
		na = read_io(fa, buf, CMP_CHUNK, -1);
		nb = read_io(fb, buf + CMP_CHUNK, CMP_CHUNK, -1);
		if (na < 0 || nb < 0)
			res = MAK4_DRIFT_NONE;
		else if (na != nb ||
		         (na > 0 && memcmp(buf, buf + CMP_CHUNK, (size_t)na)))
			res = MAK4_DRIFT_DIFF;
		else if (na > 0)
			continue;
		break;
	}
out:
	free(buf);
	if (fa >= 0)
		close(fa);
	if (fb >= 0)
		close(fb);
	return res;
}

int
mak4_diag_bootarg_has(const char *args, const char *token)
{
	static const char ws[] = " \t\n\r";
	size_t tlen, n;

	if (!args || !token || !*token)
		return 0;
	tlen = strlen(token);
	for (args += strspn(args, ws); *args;
	     args += n + strspn(args + n, ws)) {
		n = strcspn(args, ws);
		if (n == tlen && !memcmp(args, token, tlen))
			return 1;
	}
	return 0;
}

void
mak4_diag_format_uuid(const uint8_t u[16], char out[37])
{
	snprintf(out, 37,
	         "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-"
	         "%02X%02X%02X%02X%02X%02X",
	         u[0], u[1], u[2], u[3], u[4], u[5], u[6], u[7], u[8], u[9],
	         u[10], u[11], u[12], u[13], u[14], u[15]);
}

int
mak4_diag_macho_uuid(const void *image, size_t size, uint8_t out[16])
{
	struct mach_header_64 header;
	struct load_command cmd;
	struct uuid_command uuid;
	const unsigned char *cur = image;
	uint8_t tmp[16];
	size_t rem;
	uint32_t i;
	int found = 0;

	if (!image || !out || size < sizeof(header))
		return 0;
	memcpy(&header, cur, sizeof(header));
	if (header.magic != MH_MAGIC_64 ||
	    header.sizeofcmds > size - sizeof(header))
		return 0;
	for (cur += sizeof(header), rem = header.sizeofcmds, i = 0;
	     i < header.ncmds; i++, cur += cmd.cmdsize, rem -= cmd.cmdsize) {
		if (rem < sizeof(cmd))
			return 0;
		memcpy(&cmd, cur, sizeof(cmd));
		if (cmd.cmdsize < sizeof(cmd) || cmd.cmdsize > rem ||
		    cmd.cmdsize % 8)
			return 0;
		if (cmd.cmd == LC_UUID) {
			if (found || cmd.cmdsize != sizeof(uuid))
				return 0;
			memcpy(&uuid, cur, sizeof(uuid));
			memcpy(tmp, uuid.uuid, sizeof(tmp));
			found = 1;
		}
	}
	return found && !rem ? (memcpy(out, tmp, sizeof(tmp)), 1) : 0;
}

int
mak4_diag_file_uuid(const char *path, uint8_t out[16])
{
	struct mach_header_64 hdr;
	unsigned char *buf = NULL;
	uint64_t fsize, off = 0, ssz = 0;
	size_t total;
	int fd, ok = 0;

	if (!out || (fd = open_reg(path, &fsize)) < 0)
		return 0;
	if (find_macho_slice(fd, fsize, &off, &ssz) && ssz >= sizeof(hdr) &&
	    read_io(fd, &hdr, sizeof(hdr), (off_t)off) ==
	            (ssize_t)sizeof(hdr) &&
	    hdr.magic == MH_MAGIC_64 && hdr.sizeofcmds <= MAX_LOAD_CMDS &&
	    hdr.sizeofcmds <= ssz - sizeof(hdr)) {
		total = sizeof(hdr) + (size_t)hdr.sizeofcmds;
		if ((buf = malloc(total)) &&
		    read_io(fd, buf, total, (off_t)off) == (ssize_t)total)
			ok = mak4_diag_macho_uuid(buf, total, out);
	}
	free(buf);
	close(fd);
	return ok;
}

int
mak4_diag_libval_disabled(const char *plist_path)
{
	unsigned char *buf = NULL;
	CFDataRef data = NULL;
	CFPropertyListRef plist = NULL;
	CFTypeRef val;
	uint64_t fsize;
	int fd, res = 0, num = 0;

	if ((fd = open_reg(plist_path, &fsize)) < 0)
		return 0;
	if (fsize <= MAX_PLIST_BYTES && (buf = malloc((size_t)fsize)) &&
	    read_io(fd, buf, (size_t)fsize, 0) == (ssize_t)fsize &&
	    (data = CFDataCreateWithBytesNoCopy(kCFAllocatorDefault, buf,
	                                        (CFIndex)fsize,
	                                        kCFAllocatorNull)) &&
	    (plist = CFPropertyListCreateWithData(kCFAllocatorDefault, data,
	                                          kCFPropertyListImmutable,
	                                          NULL, NULL)) &&
	    CFGetTypeID(plist) == CFDictionaryGetTypeID() &&
	    (val = CFDictionaryGetValue((CFDictionaryRef)plist,
	                                CFSTR("DisableLibraryValidation")))) {
		if (CFGetTypeID(val) == CFBooleanGetTypeID())
			res = CFBooleanGetValue((CFBooleanRef)val) != 0;
		else if (CFGetTypeID(val) == CFNumberGetTypeID() &&
		         CFNumberGetValue((CFNumberRef)val, kCFNumberIntType,
		                          &num))
			res = num != 0;
	}
	if (plist)
		CFRelease(plist);
	if (data)
		CFRelease(data);
	free(buf);
	close(fd);
	return res;
}

void
mak4_diag_print_verbose(const char *self_path, const char *build_path)
{
	static const char *const ds[3] = { "", " (matches ./build)",
	                                   " (differs from ./build)" };
	char ver[64], bld[64], bootargs[1024], sip[32], ustr[37];
	const char *vs, *bs, *sp;
	uint32_t csr = 0;
	uint8_t actual[16];
	size_t i;
	int arm64e_abi, libval, drift, ok;

	vs = sysctl_str("kern.osproductversion", ver, sizeof(ver), "unknown");
	bs = sysctl_str("kern.osversion", bld, sizeof(bld), "unknown");
	sp = csr_get_active_config(&csr) != 0 ? "unknown" :
	     !csr                             ? "enabled" :
	     (csr & CSR_DISABLED_MASK) == CSR_DISABLED_MASK ?
	            "disabled" :
	            (snprintf(sip, sizeof(sip), "custom(0x%x)", csr), sip);
	sysctl_str("kern.bootargs", bootargs, sizeof(bootargs), "");
	arm64e_abi = mak4_diag_bootarg_has(bootargs, "-arm64e_preview_abi");
	libval = mak4_diag_libval_disabled(
		"/Library/Preferences/com.apple.security.libraryvalidation."
		"plist");
	printf("host: macOS %s (%s), SIP %s, -arm64e_preview_abi %s, "
	       "DisableLibraryValidation %s\n",
	       vs, bs, sp, arm64e_abi ? "on" : "off", libval ? "on" : "off");
	fputs("admitted: ", stdout);
	for (i = 0; i < sizeof(admitted_images) / sizeof(*admitted_images);
	     i++) {
		const struct admitted_image *im = &admitted_images[i];

		ok = im->sym ? loaded_image_uuid(im->path, im->sym, actual) :
		               mak4_diag_file_uuid(im->path, actual);
		printf("%s%s ", i ? ", " : "", im->name);
		if (!ok)
			fputs("MISMATCH unavailable", stdout);
		else if (!memcmp(actual, im->uuid, sizeof(actual)))
			fputs("OK", stdout);
		else {
			mak4_diag_format_uuid(actual, ustr);
			printf("MISMATCH %s", ustr);
		}
	}
	drift = mak4_diag_binary_drift(self_path, build_path);
	printf("\ninstall: %s%s\n", self_path ? self_path : "unknown",
	       ds[drift >= 0 && drift < 3 ? drift : 0]);
}
