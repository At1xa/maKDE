/* Unit tests for mak4 -s / -v -s read-only diagnostic helpers. */
#define _DARWIN_C_SOURCE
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
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../src/diag.h"
#include "../src/util.h"
#include "helpers.h"

char *argv0 = "diag-test";

static void
write_bytes(const char *path, const void *buf, size_t len)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);

	CHECK(fd >= 0);
	CHECK(mak4_write_all(fd, buf, len) == 0);
	CHECK(close(fd) == 0);
}

static void
test_bootargs_and_uuid_fmt(void)
{
	static const uint8_t sample[16] = { 0xc5, 0x39, 0x75, 0xb1, 0x29, 0x56,
	                                    0x3e, 0xd4, 0xb6, 0x99, 0xd4, 0xce,
	                                    0x2e, 0x6a, 0x60, 0x2c };
	char out[37];

	CHECK(mak4_diag_bootarg_has("-arm64e_preview_abi",
	                            "-arm64e_preview_abi"));
	CHECK(mak4_diag_bootarg_has("debug=0x100\t-arm64e_preview_abi "
	                            "keepsyms=1\n",
	                            "-arm64e_preview_abi"));
	CHECK(!mak4_diag_bootarg_has("-arm64e_preview_abi2",
	                             "-arm64e_preview_abi"));
	CHECK(!mak4_diag_bootarg_has("x-arm64e_preview_abi",
	                             "-arm64e_preview_abi"));
	CHECK(!mak4_diag_bootarg_has("", "-arm64e_preview_abi"));
	CHECK(!mak4_diag_bootarg_has(NULL, "-arm64e_preview_abi"));

	mak4_diag_format_uuid(sample, out);
	CHECK(!strcmp(out, "C53975B1-2956-3ED4-B699-D4CE2E6A602C"));
}

static void
test_macho_and_file_uuid(const char *tmp)
{
	struct {
		struct mach_header_64 hdr;
		struct uuid_command uuid, dup;
	} img;
	static const uint8_t u1[16] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66,
	                                0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc,
	                                0xdd, 0xee, 0xff, 0x01 };
	static const uint8_t u2[16] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff,
	                                0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
	                                0x07, 0x08, 0x09, 0x0a };
	uint8_t got[16];
	size_t sz = sizeof(img.hdr) + sizeof(img.uuid), i;
	char p_thin[PATH_MAX], p_fat[PATH_MAX], p_bad[PATH_MAX];
	unsigned char fatbuf[256];
	struct fat_header fh;
	struct fat_arch fa[2];

	memset(&img, 0, sizeof(img));
	img.hdr.magic = MH_MAGIC_64;
	img.hdr.ncmds = 1;
	img.hdr.sizeofcmds = sizeof(img.uuid);
	img.uuid.cmd = LC_UUID;
	img.uuid.cmdsize = sizeof(img.uuid);
	memcpy(img.uuid.uuid, u1, sizeof(u1));

	CHECK(mak4_diag_macho_uuid(&img, sz, got));
	CHECK(memcmp(got, u1, sizeof(u1)) == 0);
	for (i = 0; i < sz; i++)
		CHECK(!mak4_diag_macho_uuid(&img, i, got));

	img.hdr.ncmds = 2;
	img.dup = img.uuid;
	img.hdr.sizeofcmds += sizeof(img.dup);
	CHECK(!mak4_diag_macho_uuid(&img, sizeof(img), got));

	img.hdr.ncmds = 1;
	img.hdr.sizeofcmds = sizeof(img.uuid);
	snprintf(p_thin, sizeof(p_thin), "%s/thin.macho", tmp);
	write_bytes(p_thin, &img, sz);
	memset(got, 0, sizeof(got));
	CHECK(mak4_diag_file_uuid(p_thin, got));
	CHECK(memcmp(got, u1, sizeof(u1)) == 0);

	/* Fat binary with arm64e.x1 slice first and arm64e slice second. */
	memset(fatbuf, 0, sizeof(fatbuf));
	fh.magic = OSSwapHostToBigInt32(FAT_MAGIC);
	fh.nfat_arch = OSSwapHostToBigInt32(2);
	memset(fa, 0, sizeof(fa));
	fa[0].cputype = (cpu_type_t)OSSwapHostToBigInt32(CPU_TYPE_ARM64);
	fa[0].cpusubtype = (cpu_subtype_t)OSSwapHostToBigInt32(0x8000000cu);
	fa[0].offset = OSSwapHostToBigInt32(64);
	fa[0].size = OSSwapHostToBigInt32((uint32_t)sz);
	fa[1].cputype = (cpu_type_t)OSSwapHostToBigInt32(CPU_TYPE_ARM64);
	fa[1].cpusubtype = (cpu_subtype_t)OSSwapHostToBigInt32(
		0x80000000u | (uint32_t)CPU_SUBTYPE_ARM64E);
	fa[1].offset = OSSwapHostToBigInt32(144);
	fa[1].size = OSSwapHostToBigInt32((uint32_t)sz);
	memcpy(fatbuf, &fh, sizeof(fh));
	memcpy(fatbuf + sizeof(fh), fa, sizeof(fa));
	memcpy(fatbuf + 64, &img, sz);
	memcpy(img.uuid.uuid, u2, sizeof(u2));
	memcpy(fatbuf + 144, &img, sz);

	snprintf(p_fat, sizeof(p_fat), "%s/fat.macho", tmp);
	write_bytes(p_fat, fatbuf, sizeof(fatbuf));
	memset(got, 0, sizeof(got));
	CHECK(mak4_diag_file_uuid(p_fat, got));
	CHECK(memcmp(got, u2, sizeof(u2)) == 0);

	snprintf(p_bad, sizeof(p_bad), "%s/not.macho", tmp);
	write_bytes(p_bad, "not-a-macho", 11);
	CHECK(!mak4_diag_file_uuid(p_bad, got));
	CHECK(!mak4_diag_file_uuid("/nonexistent/mak4-diag", got));
}

static void
test_binary_drift(const char *tmp)
{
	char pa[PATH_MAX], pb[PATH_MAX], pc[PATH_MAX], pm[PATH_MAX];
	unsigned char *buf;
	size_t n = 100000, i;

	buf = emalloc(n);
	for (i = 0; i < n; i++)
		buf[i] = (unsigned char)(i * 31u + 7u);
	snprintf(pa, sizeof(pa), "%s/self", tmp);
	snprintf(pb, sizeof(pb), "%s/same", tmp);
	snprintf(pc, sizeof(pc), "%s/diff", tmp);
	snprintf(pm, sizeof(pm), "%s/missing", tmp);

	write_bytes(pa, buf, n);
	write_bytes(pb, buf, n);
	buf[n - 1] ^= 0x55u;
	write_bytes(pc, buf, n);
	free(buf);

	CHECK(mak4_diag_binary_drift(pa, pm) == MAK4_DRIFT_NONE);
	CHECK(mak4_diag_binary_drift(pa, pa) == MAK4_DRIFT_MATCH);
	CHECK(mak4_diag_binary_drift(pa, pb) == MAK4_DRIFT_MATCH);
	CHECK(mak4_diag_binary_drift(pa, pc) == MAK4_DRIFT_DIFF);
	write_bytes(pc, "short", 5);
	CHECK(mak4_diag_binary_drift(pa, pc) == MAK4_DRIFT_DIFF);
}

static void
test_libval_plist(const char *tmp)
{
	char p[PATH_MAX];

	snprintf(p, sizeof(p), "%s/lv.plist", tmp);
	CHECK(mak4_diag_libval_disabled(p) == 0);

	CHECK(mak4_write_text(p, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
	                         "<plist version=\"1.0\"><dict>"
	                         "<key>DisableLibraryValidation</key><true/>"
	                         "</dict></plist>\n") == 0);
	CHECK(mak4_diag_libval_disabled(p) == 1);

	CHECK(mak4_write_text(p, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
	                         "<plist version=\"1.0\"><dict>"
	                         "<key>DisableLibraryValidation</key><false/>"
	                         "</dict></plist>\n") == 0);
	CHECK(mak4_diag_libval_disabled(p) == 0);

	CHECK(mak4_write_text(p,
	                      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
	                      "<plist version=\"1.0\"><dict>"
	                      "<key>DisableLibraryValidation</key>"
	                      "<integer>1</integer></dict></plist>\n") == 0);
	CHECK(mak4_diag_libval_disabled(p) == 1);

	CHECK(mak4_write_text(p, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
	                         "<plist version=\"1.0\"><dict/></plist>\n") ==
	      0);
	CHECK(mak4_diag_libval_disabled(p) == 0);
}

static void
run_mock_root_case(const char *sock, int mode, int want_rc, const char *needle)
{
	struct sockaddr_un sa;
	char err[256];
	int srv, rc;
	pid_t pid;

	unlink(sock);
	memset(&sa, 0, sizeof(sa));
	sa.sun_family = AF_UNIX;
	CHECK(strlen(sock) < sizeof(sa.sun_path));
	strcpy(sa.sun_path, sock);

	srv = socket(AF_UNIX, SOCK_STREAM, 0);
	CHECK(srv >= 0);
	CHECK(bind(srv, (struct sockaddr *)&sa, sizeof(sa)) == 0);
	if (mode == 0) {
		/* Bound socket with no listener: stale/refused. */
		close(srv);
		rc = mak4_diag_ping_root(sock, err, sizeof(err));
		CHECK(rc < 0 && strstr(err, needle));
		unlink(sock);
		return;
	}
	CHECK(listen(srv, 4) == 0);
	fflush(NULL);
	pid = fork();
	CHECK(pid >= 0);
	if (!pid) {
		uint8_t req[8], rep[8] = { 0 };
		int c = accept(srv, NULL, NULL);

		close(srv);
		if (c < 0)
			_exit(1);
		if (read(c, req, sizeof(req)) != 8)
			_exit(2);
		if (mode == 1) {
			/* Valid ping reply: kr=0, port=0. */
			if (write(c, rep, sizeof(rep)) != 8)
				_exit(3);
		} else if (mode == 2) {
			/* Nonzero kr reply. */
			rep[0] = 5;
			if (write(c, rep, sizeof(rep)) != 8)
				_exit(3);
		}
		/* mode == 3 closes without replying (EOF). */
		close(c);
		_exit(0);
	}
	close(srv);
	rc = mak4_diag_ping_root(sock, err, sizeof(err));
	CHECK(test_wait_pid(pid) == 0);
	unlink(sock);
	if (want_rc == 0)
		CHECK(rc == 0);
	else
		CHECK(rc < 0 && strstr(err, needle));
}

static void
test_root_socket_ping(const char *tmp)
{
	char sock[PATH_MAX], err[256];

	snprintf(sock, sizeof(sock), "%s/missing.sock", tmp);
	CHECK(mak4_diag_ping_root(sock, err, sizeof(err)) < 0);
	CHECK(strstr(err, "No such file"));

	snprintf(sock, sizeof(sock), "%s/test.sock", tmp);
	run_mock_root_case(sock, 0, -1, "refused");
	run_mock_root_case(sock, 1, 0, NULL);
	run_mock_root_case(sock, 2, -1, "bad reply");
	run_mock_root_case(sock, 3, -1, "closed connection");
}

static void
test_exe_pid(void)
{
	char me[4096];
	pid_t pid;

	CHECK(mak4_proc_path(getpid(), me, sizeof(me)));
	pid = mak4_diag_exe_pid(me);
	CHECK(pid > 0 && pid <= getpid());
	CHECK(mak4_diag_exe_pid("/nonexistent/mak4-diag-exe") == 0);
}

static char *
capture_verbose(const char *self_path, const char *build_path)
{
	int p[2];
	pid_t pid;
	char *out;

	CHECK(pipe(p) == 0);
	fflush(NULL);
	pid = fork();
	CHECK(pid >= 0);
	if (!pid) {
		close(p[0]);
		CHECK(dup2(p[1], STDOUT_FILENO) >= 0);
		close(p[1]);
		mak4_diag_print_verbose(self_path, build_path);
		fflush(NULL);
		_exit(0);
	}
	close(p[1]);
	out = read_descriptor(p[0], 1);
	close(p[0]);
	CHECK(test_wait_pid(pid) == 0);
	return out;
}

static void
test_verbose_footer(const char *tmp)
{
	char pa[PATH_MAX], pb[PATH_MAX], pm[PATH_MAX], *out;

	snprintf(pa, sizeof(pa), "%s/bin-a", tmp);
	snprintf(pb, sizeof(pb), "%s/bin-b", tmp);
	snprintf(pm, sizeof(pm), "%s/bin-missing", tmp);
	write_bytes(pa, "same-bytes", 10);
	write_bytes(pb, "diff-bytes-2", 12);

	out = capture_verbose(pa, pa);
	CHECK(strstr(out, "host: macOS ") && strstr(out, "SIP ") &&
	      strstr(out, "-arm64e_preview_abi ") &&
	      strstr(out, "DisableLibraryValidation "));
	CHECK(strstr(out, "admitted: Dock ") &&
	      strstr(out, "ControlCenter ") && strstr(out, "WindowServer ") &&
	      strstr(out, "SkyLight ") && strstr(out, "AppKit ") &&
	      strstr(out, "QuartzCore "));
	CHECK(strstr(out, "install: ") && strstr(out, "(matches ./build)\n"));
	free(out);

	out = capture_verbose(pa, pb);
	CHECK(strstr(out, "install: ") &&
	      strstr(out, "(differs from ./build)\n"));
	free(out);

	out = capture_verbose(pa, pm);
	CHECK(strstr(out, "install: ") && !strstr(out, "./build"));
	free(out);
}

int
main(void)
{
	char tmp[PATH_MAX];

	test_mkdtemp(tmp, sizeof(tmp), "mak4-diag");
	test_bootargs_and_uuid_fmt();
	test_macho_and_file_uuid(tmp);
	test_binary_drift(tmp);
	test_libval_plist(tmp);
	test_root_socket_ping(tmp);
	test_exe_pid();
	test_verbose_footer(tmp);
	mak4_remove_tree(tmp, 1);
	puts("PASS: diagnostics helpers (socket ping, binary drift, Mach-O "
	     "UUID, boot-args, library validation)");
	return 0;
}
