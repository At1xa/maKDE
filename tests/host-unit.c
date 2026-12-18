/* Consolidated host-arch unit & property proofs (0-fork where possible). */
#define _DARWIN_C_SOURCE
#include <Accelerate/Accelerate.h>
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <compression.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <libkern/OSByteOrder.h>
#include <limits.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/xattr.h>
#include <unistd.h>
#include <zlib.h>

#include "helpers.h"

static int hu_wait_hook(pid_t pid, long *maxrss);

#undef _DARWIN_C_SOURCE
#define mkd_wait hu_wait_hook
#define main mkd_main_orig
#include "../src/mkd.c"
#undef main
#undef mkd_wait

int mkd_wait(pid_t pid, long *maxrss);

#undef _DARWIN_C_SOURCE
#undef LEN
#undef S
#undef F
#undef W
#define argv0 install_argv0
#define errf install_errf
#define sd install_sd
#define main install_main_orig
#define MKD_FD_INHERIT inst_FD_INHERIT
#define MKD_FD_NULL inst_FD_NULL
#define mkd_parse_toggle inst_parse_toggle
#define vec inst_vec
#define mkd_sb inst_sb
#define vpush inst_vpush
#define vpush_owned inst_vpush_owned
#define vpushv inst_vpushv
#define vpushf inst_vpushf
#define mkd_vpushm inst_vpushm
#define mkd_vec_has inst_vec_has
#define mkd_vec_add_unique inst_vec_add_unique
#define vargv inst_vargv
#define vfree inst_vfree
#define mkd_list_entries inst_list_entries
#define mkd_sb_add inst_sb_add
#define mkd_sb_adds inst_sb_adds
#define mkd_sb_addc inst_sb_addc
#define mkd_sb_addf inst_sb_addf
#define mkd_sb_free inst_sb_free
#include "../src/install.c"
#undef mkd_sb_free
#undef mkd_sb_addf
#undef mkd_sb_addc
#undef mkd_sb_adds
#undef mkd_sb_add
#undef mkd_list_entries
#undef vfree
#undef vargv
#undef mkd_vec_add_unique
#undef mkd_vec_has
#undef mkd_vpushm
#undef vpushf
#undef vpushv
#undef vpush_owned
#undef vpush
#undef mkd_sb
#undef vec
#undef mkd_parse_toggle
#undef MKD_FD_NULL
#undef MKD_FD_INHERIT
#undef main
#undef sd
#undef errf
#undef argv0
#undef LEN
#undef S
#undef F
#undef W

int
inst_list_entries(const char *d, struct inst_vec *iv, int o)
{
	struct vec v = { 0 };
	int rc = mkd_list_entries(d, &v, o);

	iv->v = v.v;
	iv->n = v.n;
	iv->cap = v.cap;
	return rc;
}

void
inst_vfree(struct inst_vec *iv)
{
	struct vec v = { iv->v, iv->n, iv->cap };

	vfree(&v);
	iv->v = NULL;
	iv->n = 0;
	iv->cap = 0;
}

#include "../src/cache-publish.h"
#include "../src/icon-bitmap.h"
#include "../src/icon-theme.h"

/* =========================================================================
 * 1. asset-path: exhaustive 2^3 x 2^3 precedence matrix & truncation checks
 * ========================================================================= */

static void
clear_path_env(void)
{
	unsetenv("MKD_DATA_DIR");
	unsetenv("XDG_DATA_HOME");
	unsetenv("MKD_CONFIG_DIR");
	unsetenv("XDG_CONFIG_HOME");
	unsetenv("MKD_ROOT");
	unsetenv("MKD_LOOK_AND_FEEL");
	unsetenv("MKD_THEME");
	unsetenv("MKD_ICON_THEME");
	unsetenv("MKD_COLOR_SCHEME");
}

static void
test_asset_path_suite(const char *tmp)
{
	static const struct {
		const char *in, *want;
	} legacy[] = {
		{ "assets/oxygen-panel", "assets/panel" },
		{ "/x/assets/oxygen-dock/pieces.tsv",
		  "/x/assets/dock/pieces.tsv" },
		{ "assets/oxygen-tasks", "assets/tasks" },
		{ "assets/oxygen-tray/colors", "assets/tray/colors" },
		{ "assets/oxygen-buttons", "assets/buttons" },
		{ "assets/oxygen/places/folder",
		  "assets/icons/places/folder" },
		{ "assets/oxygen", "assets/icons" },
		{ "assets/custom/panel", NULL },
		{ "assets/oxygen-other", NULL },
	};
	char root[PATH_MAX], home[PATH_MAX], xdg[PATH_MAX], data[PATH_MAX];
	char out[PATH_MAX], want[PATH_MAX], p_data[PATH_MAX],
		p_build[PATH_MAX];
	char p_root[PATH_MAX], dir[1024];
	int em, xm;
	size_t i, cap;

	/* Legacy path rewrites + exact size truncation checks. */
	for (i = 0; i < TEST_LEN(legacy); i++) {
		const char *got =
			mkd_asset_path(legacy[i].in, out, sizeof(out));
		if (legacy[i].want) {
			size_t wlen = strlen(legacy[i].want);
			CHECK(!strcmp(got, legacy[i].want));
			for (cap = 1; cap <= wlen + 2; cap++) {
				char tb[128];
				const char *tg =
					mkd_asset_path(legacy[i].in, tb, cap);
				size_t exp = cap - 1 < wlen ? cap - 1 : wlen;
				CHECK(tg == tb && strlen(tg) == exp &&
				      !memcmp(tg, legacy[i].want, exp));
			}
		} else {
			CHECK(got == legacy[i].in);
		}
	}

	snprintf(root, sizeof(root), "%s/ap-root", tmp);
	snprintf(home, sizeof(home), "%s/ap-home", tmp);
	snprintf(xdg, sizeof(xdg), "%s/ap-xdg", tmp);
	snprintf(data, sizeof(data), "%s/ap-data", tmp);
	test_mkdir_p(root);
	test_mkdir_p(home);

	/* Guard checks. */
	clear_path_env();
	unsetenv("HOME");
	CHECK(!mkd_asset_dir(root, NULL, out, sizeof(out)));
	CHECK(!mkd_asset_dir(root, "", out, sizeof(out)));
	CHECK(!mkd_asset_dir(root, "panel", NULL, sizeof(out)));
	CHECK(!mkd_asset_dir(root, "panel", out, 0));
	CHECK(!mkd_asset_dir(NULL, "panel", out, sizeof(out)));
	CHECK(!mkd_asset_dir("", "panel", out, sizeof(out)));

	/* Exhaustive 2^3 x 2^3 = 64 precedence matrix over
	 * {MKD_DATA_DIR, XDG_DATA_HOME, HOME} x
	 * {data/assets, root/build/assets, root/assets}. */
	snprintf(p_build, sizeof(p_build), "%s/build/assets/panel", root);
	snprintf(p_root, sizeof(p_root), "%s/assets/panel", root);
	for (em = 0; em < 8; em++) {
		char base[PATH_MAX];
		int has_data = 0;

		clear_path_env();
		unsetenv("HOME");
		if (em & 4)
			CHECK(setenv("MKD_DATA_DIR", data, 1) == 0);
		if (em & 2)
			CHECK(setenv("XDG_DATA_HOME", xdg, 1) == 0);
		if (em & 1)
			CHECK(setenv("HOME", home, 1) == 0);

		/* Reference spec for base data dir. */
		if (em & 4) {
			snprintf(base, sizeof(base), "%s", data);
			has_data = 1;
		} else if (em & 2) {
			snprintf(base, sizeof(base), "%s/makde", xdg);
			has_data = 1;
		} else if (em & 1) {
			snprintf(base, sizeof(base), "%s/.local/share/makde",
			         home);
			has_data = 1;
		}
		snprintf(p_data, sizeof(p_data), "%s/assets/panel", base);

		for (xm = 0; xm < 8; xm++) {
			size_t wlen;
			test_rmtree(p_data);
			test_rmtree(p_build);
			test_rmtree(p_root);
			if (has_data && (xm & 4))
				test_mkdir_p(p_data);
			if (xm & 2)
				test_mkdir_p(p_build);
			if (xm & 1)
				test_mkdir_p(p_root);

			/* Reference spec for mkd_asset_dir. */
			if (has_data && (xm & 4))
				snprintf(want, sizeof(want), "%s", p_data);
			else if (xm & 2)
				snprintf(want, sizeof(want), "%s", p_build);
			else if (xm & 1)
				snprintf(want, sizeof(want), "%s", p_root);
			else if (has_data)
				snprintf(want, sizeof(want), "%s", p_data);
			else
				snprintf(want, sizeof(want), "%s", p_build);

			CHECK(mkd_asset_dir(root, "panel", out, sizeof(out)));
			CHECK(!strcmp(out, want));
			wlen = strlen(want);
			CHECK(!mkd_asset_dir(root, "panel", out, wlen));
			CHECK(mkd_asset_dir(root, "panel", out, wlen + 1) &&
			      !strcmp(out, want));
		}
		test_rmtree(p_data);
	}
	test_rmtree(p_build);
	test_rmtree(p_root);

	/* Regular files at candidate paths must not match as directories. */
	clear_path_env();
	CHECK(setenv("HOME", home, 1) == 0);
	snprintf(p_data, sizeof(p_data), "%s/.local/share/makde/assets/panel",
	         home);
	test_write_text(p_data, "f");
	test_write_text(p_build, "f");
	test_write_text(p_root, "f");
	CHECK(mkd_asset_dir(root, "panel", out, sizeof(out)) &&
	      !strcmp(out, p_data));
	unsetenv("HOME");
	CHECK(mkd_asset_dir(root, "panel", out, sizeof(out)) &&
	      !strcmp(out, p_build));
	CHECK(unlink(p_data) == 0 && unlink(p_build) == 0 &&
	      unlink(p_root) == 0);

	/* mkd_kde_search_dir + mkd_config_dir truncation & precedence. */
	{
		char inst_root[PATH_MAX], e0[PATH_MAX], e2[PATH_MAX],
			e3[PATH_MAX], e7[PATH_MAX];
		const char *exp[8];
		size_t idx;

		snprintf(inst_root, sizeof(inst_root), "%s/inst/libexec/makde",
		         tmp);
		test_mkdir_p(inst_root);
		clear_path_env();
		CHECK(setenv("HOME", home, 1) == 0 &&
		      setenv("XDG_DATA_HOME", xdg, 1) == 0 &&
		      setenv("MKD_DATA_DIR", data, 1) == 0 &&
		      setenv("MKD_ROOT", inst_root, 1) == 0);
		snprintf(e0, sizeof(e0), "%s/kde", data);
		snprintf(e2, sizeof(e2), "%s/makde/kde", xdg);
		snprintf(e3, sizeof(e3), "%s/makde", xdg);
		snprintf(e7, sizeof(e7), "%s/inst/share/makde", tmp);
		exp[0] = e0;
		exp[1] = data;
		exp[2] = e2;
		exp[3] = e3;
		exp[4] = xdg;
		exp[5] = "/opt/homebrew/share";
		exp[6] = "/usr/local/share";
		exp[7] = e7;
		for (idx = 0; idx < 8; idx++) {
			size_t el = strlen(exp[idx]);
			CHECK(mkd_kde_search_dir(idx, dir, sizeof(dir)) == 1 &&
			      !strcmp(dir, exp[idx]));
			CHECK(mkd_kde_search_dir(idx, dir, el) == 0);
			CHECK(mkd_kde_search_dir(idx, dir, el + 1) == 1);
		}
		CHECK(mkd_kde_search_dir(8, dir, sizeof(dir)) == -1);
		unsetenv("XDG_DATA_HOME");
		snprintf(want, sizeof(want), "%s/.local/share/makde/kde",
		         home);
		CHECK(mkd_kde_search_dir(2, dir, sizeof(dir)) == 1 &&
		      !strcmp(dir, want));
	}
	{
		char ccfg[PATH_MAX], cxdg[PATH_MAX];
		size_t wl;

		snprintf(ccfg, sizeof(ccfg), "%s/ccfg", tmp);
		snprintf(cxdg, sizeof(cxdg), "%s/cxdg", tmp);
		clear_path_env();
		unsetenv("HOME");
		CHECK(!mkd_config_dir(NULL, sizeof(out)) &&
		      !mkd_config_dir(out, 0) &&
		      !mkd_config_dir(out, sizeof(out)));
		CHECK(setenv("HOME", home, 1) == 0);
		snprintf(want, sizeof(want), "%s/.config/makde", home);
		wl = strlen(want);
		CHECK(!mkd_config_dir(out, wl) &&
		      mkd_config_dir(out, wl + 1) && !strcmp(out, want));
		CHECK(setenv("XDG_CONFIG_HOME", cxdg, 1) == 0);
		snprintf(want, sizeof(want), "%s/makde", cxdg);
		CHECK(mkd_config_dir(out, sizeof(out)) && !strcmp(out, want));
		CHECK(setenv("MKD_CONFIG_DIR", ccfg, 1) == 0);
		CHECK(mkd_config_dir(out, sizeof(out)) && !strcmp(out, ccfg));
	}
}

/* =========================================================================
 * 2. cache-publish: RENAME_EXCL/RENAME_SWAP postconditions & gen-tag proof
 * ========================================================================= */

struct cp_worker_ctx {
	const char *root;
	const char *cached;
	int tid;
	_Atomic int *start;
};

static void *
cp_swap_worker(void *arg)
{
	struct cp_worker_ctx *w = arg;
	char stage[PATH_MAX], tag[64];
	int j;

	while (!atomic_load_explicit(w->start, memory_order_acquire))
		sched_yield();
	for (j = 0; j < 25; j++) {
		snprintf(stage, sizeof(stage), "%s/w%d-%d", w->root, w->tid,
		         j);
		snprintf(tag, sizeof(tag), "gen-%d-%d", w->tid, j);
		test_write_textf(stage, "pieces.tsv", tag);
		test_write_textf(stage, "piece.png", tag);
		/* Defer removing swapped-out dirs until readers finish openat.
		 */
		CHECK(cache_publish(stage, w->cached) == 1);
	}
	return NULL;
}

static void
read_fd_str(int fd, char *buf, size_t cap)
{
	ssize_t n = read(fd, buf, cap - 1);

	CHECK(n > 0);
	buf[n] = '\0';
}

static void
test_cache_publish_suite(const char *tmp)
{
	char base[PATH_MAX], cached[PATH_MAX], stage[PATH_MAX], file[PATH_MAX];
	char badsrc[PATH_MAX], fbuf[64], t1[64], t2[64];
	struct stat st_before, st_after;
	struct cp_worker_ctx wctx[4];
	pthread_t th[4];
	_Atomic int start = 0;
	int i, fd;

	snprintf(base, sizeof(base), "%s/cp", tmp);
	snprintf(cached, sizeof(cached), "%s/cached", base);
	snprintf(stage, sizeof(stage), "%s/stage", base);
	test_mkdir_p(base);

	/* Error postcondition: missing source fails without creating target.
	 */
	snprintf(badsrc, sizeof(badsrc), "%s/no-such", base);
	CHECK(cache_publish(badsrc, cached) == -1 && !test_exists(cached));

	/* RENAME_EXCL: returns 0 iff target absent; stage consumed. */
	test_write_textf(stage, "pieces.tsv", "gen-init");
	test_write_textf(stage, "piece.png", "gen-init");
	CHECK(cache_publish(stage, cached) == 0);
	CHECK(!test_exists(stage));
	CHECK(lstat(cached, &st_before) == 0 && S_ISDIR(st_before.st_mode));

	/* Error postcondition on existing target preserves inode & bytes. */
	CHECK(cache_publish(badsrc, cached) == -1);
	CHECK(lstat(cached, &st_after) == 0 &&
	      st_before.st_ino == st_after.st_ino);
	snprintf(file, sizeof(file), "%s/pieces.tsv", cached);
	test_read_buf(file, t1, sizeof(t1));
	CHECK(!strcmp(t1, "gen-init"));

	/* RENAME_SWAP: returns 1 iff target exists; previous dir at stage. */
	test_write_textf(stage, "pieces.tsv", "gen-v2");
	test_write_textf(stage, "piece.png", "gen-v2");
	test_write_textf(cached, "orphan.png", "old");
	CHECK(cache_publish(stage, cached) == 1);
	snprintf(file, sizeof(file), "%s/pieces.tsv", cached);
	test_read_buf(file, t1, sizeof(t1));
	CHECK(!strcmp(t1, "gen-v2"));
	snprintf(file, sizeof(file), "%s/orphan.png", stage);
	test_read_buf(file, t2, sizeof(t2));
	CHECK(!strcmp(t2, "old"));
	test_rmtree(stage);

	/* Concurrent swap proof: open fd survives & directory snapshots see
	 * coherent matching (pieces.tsv, piece.png) generation pairs. */
	snprintf(file, sizeof(file), "%s/piece.png", cached);
	fd = open(file, O_RDONLY);
	CHECK(fd >= 0);
	for (i = 0; i < 4; i++) {
		wctx[i].root = base;
		wctx[i].cached = cached;
		wctx[i].tid = i;
		wctx[i].start = &start;
		CHECK(pthread_create(&th[i], NULL, cp_swap_worker, &wctx[i]) ==
		      0);
	}
	atomic_store_explicit(&start, 1, memory_order_release);
	for (i = 0; i < 1500; i++) {
		int dfd = open(cached, O_RDONLY | O_DIRECTORY);
		int f1, f2;

		CHECK(dfd >= 0);
		f1 = openat(dfd, "pieces.tsv", O_RDONLY);
		f2 = openat(dfd, "piece.png", O_RDONLY);
		CHECK(f1 >= 0 && f2 >= 0);
		read_fd_str(f1, t1, sizeof(t1));
		read_fd_str(f2, t2, sizeof(t2));
		CHECK(!strncmp(t1, "gen-", 4) && !strcmp(t1, t2));
		close(f1);
		close(f2);
		close(dfd);
	}
	for (i = 0; i < 4; i++)
		CHECK(pthread_join(th[i], NULL) == 0);
	read_fd_str(fd, fbuf, sizeof(fbuf));
	CHECK(!strcmp(fbuf, "gen-v2") && close(fd) == 0);
}

/* =========================================================================
 * 3. diag: 1-thread socket listener, FAT_MAGIC_64 fuzzing, 0 live dlopen
 * ========================================================================= */

struct diag_srv_ctx {
	int srv_fd;
	int nreqs;
	const int *modes;
};

static void *
diag_mock_server(void *arg)
{
	struct diag_srv_ctx *s = arg;
	int i;

	for (i = 0; i < s->nreqs; i++) {
		uint32_t req[2], rep[2] = { 0, 0 };
		int c = accept(s->srv_fd, NULL, NULL);

		if (c < 0)
			break;
		if (read(c, req, sizeof(req)) == (ssize_t)sizeof(req)) {
			if (s->modes[i] == 1) {
				rep[0] = 0;
				rep[1] = OSSwapHostToLittleInt32(4096u);
				(void)write(c, rep, sizeof(rep));
			} else if (s->modes[i] == 2) {
				rep[0] = OSSwapHostToLittleInt32(5u);
				(void)write(c, rep, sizeof(rep));
			}
		}
		close(c);
	}
	return NULL;
}

static void
test_diag_suite(const char *tmp)
{
	static const uint8_t u1[16] = { 0xc5, 0x39, 0x75, 0xb1, 0x29, 0x56,
	                                0x3e, 0xd4, 0xb6, 0x99, 0xd4, 0xce,
	                                0x2e, 0x6a, 0x60, 0x2c };
	static const uint8_t u2[16] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff,
	                                0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
	                                0x07, 0x08, 0x09, 0x0a };
	static const int modes[3] = { 1, 2, 3 };
	struct {
		struct mach_header_64 hdr;
		struct uuid_command uuid;
	} img;
	char ustr[37], p[PATH_MAX], p2[PATH_MAX], p3[PATH_MAX], err[256];
	char me[4096];
	uint8_t got[16];
	unsigned char fat[320];
	struct fat_header fh;
	struct fat_arch fa[2];
	struct fat_arch_64 fa64[2];
	struct sockaddr_un sa;
	struct diag_srv_ctx sctx;
	pthread_t th;
	uint64_t rss_bytes = 0;
	size_t sz = sizeof(img);
	int srv;

	/* bootargs + uuid format */
	CHECK(mkd_diag_bootarg_has("-arm64e_preview_abi",
	                           "-arm64e_preview_abi"));
	CHECK(mkd_diag_bootarg_has("debug=0x100\t-arm64e_preview_abi k=1\n",
	                           "-arm64e_preview_abi"));
	CHECK(!mkd_diag_bootarg_has("-arm64e_preview_abi2",
	                            "-arm64e_preview_abi"));
	CHECK(!mkd_diag_bootarg_has("x-arm64e_preview_abi",
	                            "-arm64e_preview_abi"));
	CHECK(!mkd_diag_bootarg_has("", "-arm64e_preview_abi") &&
	      !mkd_diag_bootarg_has(NULL, "-arm64e_preview_abi"));
	mkd_diag_format_uuid(u1, ustr);
	CHECK(!strcmp(ustr, "C53975B1-2956-3ED4-B699-D4CE2E6A602C"));

	/* Thin, FAT_MAGIC, FAT_MAGIC_64, and slice fuzz matrix. */
	memset(&img, 0, sizeof(img));
	img.hdr.magic = MH_MAGIC_64;
	img.hdr.ncmds = 1;
	img.hdr.sizeofcmds = sizeof(img.uuid);
	img.uuid.cmd = LC_UUID;
	img.uuid.cmdsize = sizeof(img.uuid);
	memcpy(img.uuid.uuid, u1, 16);

	snprintf(p, sizeof(p), "%s/thin.macho", tmp);
	test_write_bytes(p, &img, sz, 0600);
	CHECK(mkd_diag_file_uuid(p, got) && !memcmp(got, u1, 16));

	/* FAT_MAGIC (32-bit) selecting 2nd slice (arm64e). */
	memset(fat, 0, sizeof(fat));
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
	fa[1].offset = OSSwapHostToBigInt32(160);
	fa[1].size = OSSwapHostToBigInt32((uint32_t)sz);
	memcpy(fat, &fh, sizeof(fh));
	memcpy(fat + sizeof(fh), fa, sizeof(fa));
	memcpy(fat + 64, &img, sz);
	memcpy(img.uuid.uuid, u2, 16);
	memcpy(fat + 160, &img, sz);
	snprintf(p, sizeof(p), "%s/fat32.macho", tmp);
	test_write_bytes(p, fat, sizeof(fat), 0600);
	memset(got, 0, 16);
	CHECK(mkd_diag_file_uuid(p, got) && !memcmp(got, u2, 16));

	/* FAT_MAGIC_64 selecting 2nd slice (arm64e). */
	memset(fat, 0, sizeof(fat));
	fh.magic = OSSwapHostToBigInt32(FAT_MAGIC_64);
	fh.nfat_arch = OSSwapHostToBigInt32(2);
	memset(fa64, 0, sizeof(fa64));
	fa64[0].cputype = (cpu_type_t)OSSwapHostToBigInt32(CPU_TYPE_X86_64);
	fa64[0].offset = OSSwapHostToBigInt64(96);
	fa64[0].size = OSSwapHostToBigInt64(sz);
	fa64[1].cputype = (cpu_type_t)OSSwapHostToBigInt32(CPU_TYPE_ARM64);
	fa64[1].cpusubtype = (cpu_subtype_t)OSSwapHostToBigInt32(
		(uint32_t)CPU_SUBTYPE_ARM64E);
	fa64[1].offset = OSSwapHostToBigInt64(192);
	fa64[1].size = OSSwapHostToBigInt64(sz);
	memcpy(fat, &fh, sizeof(fh));
	memcpy(fat + sizeof(fh), fa64, sizeof(fa64));
	memcpy(fat + 192, &img, sz);
	snprintf(p, sizeof(p), "%s/fat64.macho", tmp);
	test_write_bytes(p, fat, sizeof(fat), 0600);
	memset(got, 0, 16);
	CHECK(mkd_diag_file_uuid(p, got) && !memcmp(got, u2, 16));

	/* Fuzz: FAT_MAGIC_64 out-of-bounds offset, size overflow, truncated.
	 */
	fa64[1].offset = OSSwapHostToBigInt64(sizeof(fat) + 16);
	memcpy(fat + sizeof(fh), fa64, sizeof(fa64));
	test_write_bytes(p, fat, sizeof(fat), 0600);
	CHECK(!mkd_diag_file_uuid(p, got));

	fa64[1].offset = OSSwapHostToBigInt64(192);
	fa64[1].size = OSSwapHostToBigInt64(UINT64_MAX - 10);
	memcpy(fat + sizeof(fh), fa64, sizeof(fa64));
	test_write_bytes(p, fat, sizeof(fat), 0600);
	CHECK(!mkd_diag_file_uuid(p, got));

	fh.nfat_arch = OSSwapHostToBigInt32(500);
	memcpy(fat, &fh, sizeof(fh));
	test_write_bytes(p, fat, 48, 0600);
	CHECK(!mkd_diag_file_uuid(p, got));

	test_write_bytes(p, "not-macho", 9, 0600);
	CHECK(!mkd_diag_file_uuid(p, got) &&
	      !mkd_diag_file_uuid("/nonexistent/mkd-diag", got));

	/* Binary drift. */
	snprintf(p, sizeof(p), "%s/dr-a", tmp);
	snprintf(p2, sizeof(p2), "%s/dr-b", tmp);
	snprintf(p3, sizeof(p3), "%s/dr-c", tmp);
	{
		unsigned char *buf = emalloc(70000);
		size_t i;
		for (i = 0; i < 70000; i++)
			buf[i] = (unsigned char)(i * 31u + 7u);
		test_write_bytes(p, buf, 70000, 0600);
		test_write_bytes(p2, buf, 70000, 0600);
		buf[69999] ^= 0x55u;
		test_write_bytes(p3, buf, 70000, 0600);
		free(buf);
	}
	CHECK(mkd_diag_binary_drift(p, "/nonexistent/dr") == MKD_DRIFT_NONE);
	CHECK(mkd_diag_binary_drift(p, p) == MKD_DRIFT_MATCH);
	CHECK(mkd_diag_binary_drift(p, p2) == MKD_DRIFT_MATCH);
	CHECK(mkd_diag_binary_drift(p, p3) == MKD_DRIFT_DIFF);
	test_write_bytes(p3, "tiny", 4, 0600);
	CHECK(mkd_diag_binary_drift(p, p3) == MKD_DRIFT_DIFF);

	/* Library validation plist parser. */
	snprintf(p, sizeof(p), "%s/lv.plist", tmp);
	CHECK(mkd_diag_libval_disabled(p) == 0);
	test_write_text(p, "<?xml version=\"1.0\"?><plist version=\"1.0\">"
	                   "<dict><key>DisableLibraryValidation</key><true/>"
	                   "</dict></plist>\n");
	CHECK(mkd_diag_libval_disabled(p) == 1);
	test_write_text(p, "<?xml version=\"1.0\"?><plist version=\"1.0\">"
	                   "<dict><key>DisableLibraryValidation</key><false/>"
	                   "</dict></plist>\n");
	CHECK(mkd_diag_libval_disabled(p) == 0);
	test_write_text(p, "<?xml version=\"1.0\"?><plist version=\"1.0\">"
	                   "<dict><key>DisableLibraryValidation</key>"
	                   "<integer>1</integer></dict></plist>\n");
	CHECK(mkd_diag_libval_disabled(p) == 1);
	test_write_text(p, "not a plist");
	CHECK(mkd_diag_libval_disabled(p) == 0);

	/* 1-thread root socket listener (0 forks, 0 live-host dlopen). */
	snprintf(p, sizeof(p), "%s/missing.sock", tmp);
	CHECK(mkd_diag_ping_root(p, err, sizeof(err)) < 0 &&
	      strstr(err, "No such file"));
	CHECK(mkd_diag_ping_root("", err, sizeof(err)) < 0);

	snprintf(p, sizeof(p), "%s/diag.sock", tmp);
	memset(&sa, 0, sizeof(sa));
	sa.sun_family = AF_UNIX;
	CHECK(strlen(p) < sizeof(sa.sun_path));
	strcpy(sa.sun_path, p);
	srv = socket(AF_UNIX, SOCK_STREAM, 0);
	CHECK(srv >= 0 && bind(srv, (struct sockaddr *)&sa, sizeof(sa)) == 0);
	close(srv);
	CHECK(mkd_diag_ping_root(p, err, sizeof(err)) < 0 &&
	      strstr(err, "refused"));
	unlink(p);

	srv = socket(AF_UNIX, SOCK_STREAM, 0);
	CHECK(srv >= 0 && bind(srv, (struct sockaddr *)&sa, sizeof(sa)) == 0 &&
	      listen(srv, 4) == 0);
	sctx.srv_fd = srv;
	sctx.nreqs = 3;
	sctx.modes = modes;
	CHECK(pthread_create(&th, NULL, diag_mock_server, &sctx) == 0);
	CHECK(mkd_diag_ping_root_rss(p, err, sizeof(err), &rss_bytes) == 0 &&
	      rss_bytes == (4096ULL << 10));
	CHECK(mkd_diag_ping_root(p, err, sizeof(err)) < 0 &&
	      strstr(err, "bad reply"));
	CHECK(mkd_diag_ping_root(p, err, sizeof(err)) < 0 &&
	      strstr(err, "closed connection"));
	CHECK(pthread_join(th, NULL) == 0);
	close(srv);
	unlink(p);

	CHECK(mkd_proc_path(getpid(), me, sizeof(me)));
	CHECK(mkd_diag_exe_pid(me) > 0 && mkd_diag_exe_pid(me) <= getpid());
	CHECK(mkd_diag_exe_pid("/nonexistent/mkd-diag-exe") == 0);
}

/* =========================================================================
 * 4. icon-bitmap: exhaustive 65,536 IEEE-754 half-float & header matrix
 * ========================================================================= */

static uint8_t
ref_f16_to_u8(uint16_t h)
{
	uint32_t sign = h >> 15;
	uint32_t exp = (h >> 10) & 0x1fu;
	uint32_t mant = h & 0x3ffu;
	double v;

	if (exp == 0x1fu)
		return (!mant && !sign) ? 255 : 0;
	v = exp ? ldexp(1.0 + (double)mant / 1024.0, (int)exp - 15) :
	          ldexp((double)mant / 1024.0, -14);
	if (sign)
		v = -v;
	if (v <= 0.0)
		return 0;
	if (v >= 1.0)
		return 255;
	return (uint8_t)lrint(v * 255.0);
}

static void
test_icon_bitmap_suite(void)
{
	static const uint32_t bad_ver[] = { 0, 1, 4, 6, 8, 10, 0xffffffffu };
	static const uint32_t bad_sc[] = { 0, 3, 4, 0xffffffffu };
	static const float bad_dim[] = { 0.f,      -1.f,      0.5f, 4097.f,
	                                 INFINITY, -INFINITY, NAN };
	unsigned char *buf, *out;
	unsigned char small[48 + 4 * 4 * 4];
	unsigned char rgba[64];
	struct mkd_icon_bitmap bm;
	uint32_t u[4], fmt;
	float dims[6], op = 1.f;
	size_t i, sz;

	/* Exhaustively verify ALL 65,536 IEEE-754 binary16 values in 1 call!
	 * 128 x 128 x 4 channels = 65,536 uint16_t elements. */
	sz = 48 + 65536u * 2u;
	buf = ecalloc(1, sz);
	out = emalloc(65536u);
	u[0] = 9;
	u[1] = 65536u * 2u;
	u[2] = 0;
	u[3] = 1;
	for (i = 0; i < 6; i++)
		dims[i] = 128.f;
	fmt = MKD_ICON_RGBA16F;
	memcpy(buf, u, 16);
	memcpy(buf + 16, dims, sizeof(dims));
	memcpy(buf + 40, &fmt, 4);
	memcpy(buf + 44, &op, 4);
	for (i = 0; i < 65536u; i++) {
		uint16_t h = (uint16_t)i;
		memcpy(buf + 48 + i * 2, &h, 2);
	}
	CHECK(mkd_icon_bitmap_read(buf, sz, &bm) && bm.offset == 48 &&
	      bm.format == MKD_ICON_RGBA16F && bm.width == 128.f);
	CHECK(mkd_icon_bitmap_rgba8(buf, sz, out, 65536u));
	CHECK(!mkd_icon_bitmap_rgba8(buf, sz, out, 65535u));
	CHECK(!mkd_icon_bitmap_rgba8(buf, sz, NULL, 65536u));
	for (i = 0; i < 65536u; i++) {
		uint8_t want = ref_f16_to_u8((uint16_t)i);
		int diff = (int)out[i] - (int)want;
		CHECKF(diff >= -1 && diff <= 1, "h=0x%04zx got=%u want=%u", i,
		       (unsigned)out[i], (unsigned)want);
		if (want == 0 && (i == 0x0000 || i == 0x8000 ||
		                  (i >= 0x7c01 && i <= 0x7fff) || i >= 0xbc00))
			CHECK(out[i] == 0);
		if (i == 0x3c00 || i == 0x7c00)
			CHECK(out[i] == 255);
	}
	free(buf);
	free(out);

	/* Header boundary matrix: v5/v9, scale 1/2, bad versions/scales/dims,
	 * every truncation 0..47. */
	memset(small, 0, sizeof(small));
	u[0] = 5;
	u[1] = 2 * 2 * 4 * 4; /* 2x2 @2x = 4x4 RGBA8 = 64 bytes */
	u[2] = 2;
	for (i = 0; i < 6; i++)
		dims[i] = 2.f;
	memcpy(small, u, 12);
	memcpy(small + 12, dims, sizeof(dims));
	small[36] = 17;
	small[36 + 63] = 243;
	CHECK(mkd_icon_bitmap_read(small, 36 + 64, &bm) && bm.scale == 2 &&
	      bm.offset == 36);
	CHECK(mkd_icon_bitmap_rgba8(small, 36 + 64, rgba, 64) &&
	      rgba[0] == 17 && rgba[63] == 243);
	CHECK(!mkd_icon_bitmap_rgba8(small, 36 + 64, rgba, 63));

	/* v9 RGBA8 valid + every truncation 0..47 rejected. */
	memset(small, 0, sizeof(small));
	u[0] = 9;
	u[1] = 64;
	u[2] = 0;
	u[3] = 2;
	fmt = MKD_ICON_RGBA8;
	memcpy(small, u, 16);
	memcpy(small + 16, dims, sizeof(dims));
	memcpy(small + 40, &fmt, 4);
	memcpy(small + 44, &op, 4);
	CHECK(mkd_icon_bitmap_read(small, 48 + 64, &bm) && bm.offset == 48);
	for (i = 0; i < 48; i++)
		CHECK(!mkd_icon_bitmap_read(small, i, &bm));
	CHECK(!mkd_icon_bitmap_read(small, 48 + 63, &bm));
	CHECK(!mkd_icon_bitmap_read(NULL, 48 + 64, &bm) &&
	      !mkd_icon_bitmap_read(small, 48 + 64, NULL));

	/* Nonzero layer, bad format, bad versions, bad scales, bad dims. */
	small[8] = 1;
	CHECK(!mkd_icon_bitmap_read(small, 48 + 64, &bm));
	small[8] = 0;
	fmt = 0xdeadbeefu;
	memcpy(small + 40, &fmt, 4);
	CHECK(!mkd_icon_bitmap_read(small, 48 + 64, &bm));
	fmt = MKD_ICON_RGBA8;
	memcpy(small + 40, &fmt, 4);
	for (i = 0; i < TEST_LEN(bad_ver); i++) {
		memcpy(small, &bad_ver[i], 4);
		CHECK(!mkd_icon_bitmap_read(small, 48 + 64, &bm));
	}
	u[0] = 9;
	memcpy(small, &u[0], 4);
	for (i = 0; i < TEST_LEN(bad_sc); i++) {
		memcpy(small + 12, &bad_sc[i], 4);
		CHECK(!mkd_icon_bitmap_read(small, 48 + 64, &bm));
	}
	u[3] = 2;
	memcpy(small + 12, &u[3], 4);
	for (i = 0; i < TEST_LEN(bad_dim); i++) {
		memcpy(small + 16, &bad_dim[i], 4);
		CHECK(!mkd_icon_bitmap_read(small, 48 + 64, &bm));
	}
}

/* =========================================================================
 * 5. mkd-install: 0-fork in-process via install_main & inode-swap proof
 * ========================================================================= */

static int
call_install_quiet(int ac, char **av)
{
	int saved, dn, rc;

	fflush(stderr);
	saved = dup(STDERR_FILENO);
	CHECK(saved >= 0);
	dn = open("/dev/null", O_WRONLY);
	CHECK(dn >= 0 && dup2(dn, STDERR_FILENO) >= 0);
	close(dn);
	rc = install_main(ac, av);
	fflush(stderr);
	CHECK(dup2(saved, STDERR_FILENO) >= 0);
	close(saved);
	return rc;
}

static void
check_no_mkd_new_leftovers(const char *bindir)
{
	DIR *dp = opendir(bindir);
	struct dirent *de;

	if (!dp)
		return;
	while ((de = readdir(dp)))
		CHECK(strncmp(de->d_name, ".mkd.new.", 9) != 0);
	closedir(dp);
}

static void
test_mkd_install_suite(const char *tmp)
{
	static const char *const bad_pf[] = { "", "relative/prefix", "/",
	                                      "/has/\n/nl" };
	char rt[PATH_MAX], dst[PATH_MAX], noman[PATH_MAX], buf[512];
	char *path, *sub, *bdir;
	struct stat st, before, after;
	size_t i;
	int held;

	snprintf(rt, sizeof(rt), "%s/inst-root", tmp);
	snprintf(dst, sizeof(dst), "%s/inst-dest", tmp);
	snprintf(noman, sizeof(noman), "%s/inst-noman", tmp);
	test_mkdir_p(rt);
	test_mkdir_p(dst);
	test_mkdir_p(noman);
	CHECK(setenv("MKD_ROOT", rt, 1) == 0);

	/* Invalid PREFIX and extra CLI args -> rc 2 (0 forks). */
	for (i = 0; i < TEST_LEN(bad_pf); i++) {
		char *av[3] = { "install", (char *)bad_pf[i], NULL };
		CHECK(call_install_quiet(2, av) == 2);
	}
	{
		char *av[5] = { "install", "/opt/makde", dst, "extra", NULL };
		CHECK(call_install_quiet(4, av) == 2);
	}

	/* Reject installing over the source tree. */
	sub = pathf("%s/libexec/makde", rt);
	test_mkdir_p(sub);
	CHECK(setenv("MKD_ROOT", sub, 1) == 0);
	{
		char *av[4] = { "install", rt, "", NULL };
		CHECK(call_install_quiet(3, av) == 1);
	}
	free(sub);
	CHECK(setenv("MKD_ROOT", rt, 1) == 0);

	/* Reject missing build/mkd. */
	test_write_textf(rt, "build/man/man1/mkd.1", ".TH MKD 1\n");
	test_write_textf(rt, "build/man/man1/.hidden", "skip\n");
	test_write_textf(rt, "build/man/man3/mkd-api.3", ".TH API 3\n");
	test_write_textf(rt, "build/man/man7/mkd-dock.7", ".TH DOCK 7\n");
	test_write_textf(rt, "build/man/man8/mkd-tests.8", ".TH T 8\n");
	{
		char *av[4] = { "install", "/opt/makde", dst, NULL };
		CHECK(call_install_quiet(3, av) == 1);
	}

	/* Fresh install: exact 0755 + man section filter {1, 7}. */
	path = pathf("%s/build/mkd", rt);
	test_write_exec(path, "mkd-v1\n");
	free(path);
	{
		char *av[4] = { "install", "/opt/makde", dst, NULL };
		CHECK(call_install_quiet(3, av) == 0);
	}
	bdir = pathf("%s/opt/makde/bin", dst);
	check_no_mkd_new_leftovers(bdir);
	path = pathf("%s/mkd", bdir);
	CHECK(lstat(path, &st) == 0 && S_ISREG(st.st_mode) &&
	      (st.st_mode & 07777) == 0755);
	test_read_buf(path, buf, sizeof(buf));
	CHECK(!strcmp(buf, "mkd-v1\n"));
	CHECK(test_is_filef(dst, "opt/makde/share/man/man1/mkd.1"));
	CHECK(test_absentf(dst, "opt/makde/share/man/man1/.hidden"));
	CHECK(test_is_filef(dst, "opt/makde/share/man/man7/mkd-dock.7"));
	CHECK(test_absentf(dst, "opt/makde/share/man/man3/mkd-api.3"));
	CHECK(test_absentf(dst, "opt/makde/share/man/man8/mkd-tests.8"));

	/* Upgrade removes legacy libexec/makde and replaces symlink. */
	test_write_textf(dst, "opt/makde/libexec/makde/makde", "old\n");
	CHECK(unlink(path) == 0 &&
	      symlink("../libexec/makde/makde", path) == 0);
	{
		char *av[4] = { "install", "/opt/makde", dst, NULL };
		CHECK(call_install_quiet(3, av) == 0);
	}
	CHECK(lstat(path, &before) == 0 && S_ISREG(before.st_mode));
	CHECK(test_absentf(dst, "opt/makde/libexec/makde"));

	/* Atomic overwrite preserves open fd and strictly changes inode. */
	held = open(path, O_RDONLY);
	CHECK(held >= 0);
	sub = pathf("%s/build/mkd", rt);
	test_write_exec(sub, "mkd-v2\n");
	free(sub);
	{
		char *av[4] = { "install", "/opt/makde", dst, NULL };
		CHECK(call_install_quiet(3, av) == 0);
	}
	read_fd_str(held, buf, sizeof(buf));
	CHECK(!strcmp(buf, "mkd-v1\n") && close(held) == 0);
	CHECK(lstat(path, &after) == 0 && S_ISREG(after.st_mode) &&
	      before.st_ino != after.st_ino &&
	      (after.st_mode & 07777) == 0755);
	test_read_buf(path, buf, sizeof(buf));
	CHECK(!strcmp(buf, "mkd-v2\n"));
	check_no_mkd_new_leftovers(bdir);

	/* Failure cleanup invariant: rename onto directory cleans .mkd.new.*.
	 */
	CHECK(unlink(path) == 0);
	test_mkdir_p(path);
	{
		char *av[4] = { "install", "/opt/makde", dst, NULL };
		CHECK(call_install_quiet(3, av) == 1);
	}
	check_no_mkd_new_leftovers(bdir);
	test_rmtree(path);
	free(path);
	free(bdir);

	/* Empty DESTDIR writes build/.install-prefix; no build/man succeeds.
	 */
	{
		char *av[3] = { "install", dst, NULL };
		CHECK(call_install_quiet(2, av) == 0);
	}
	path = pathf("%s/build/.install-prefix", rt);
	test_read_buf(path, buf, sizeof(buf));
	CHECK(strstr(buf, dst) != NULL);
	free(path);
	path = pathf("%s/build/man", rt);
	test_rmtree(path);
	free(path);
	{
		char *av[4] = { "install", "/opt/makde", noman, NULL };
		CHECK(call_install_quiet(3, av) == 0);
	}
	CHECK(test_is_filef(noman, "opt/makde/bin/mkd") &&
	      test_absentf(noman, "opt/makde/share/man"));
}

/* =========================================================================
 * 6. report: 0-fork open_memstream + exhaustive 4^3 = 64 Dock rollup lattice
 * ========================================================================= */

static unsigned mock_rss_calls;

static uint64_t
mock_rss_fn(pid_t pid)
{
	mock_rss_calls++;
	if (pid == getpid())
		return 10ULL << 20;
	return 4ULL << 20;
}

static int
run_report_mem(struct mkd_report *rep, const char *dir, int ac,
               char *const av[], char **out_buf)
{
	size_t len = 0;
	int rc;

	*out_buf = NULL;
	rep->out = open_memstream(out_buf, &len);
	CHECK(rep->out != NULL);
	rc = mkd_report_row(rep, dir, ac, av);
	CHECK(fclose(rep->out) == 0);
	rep->out = NULL;
	return rc;
}

/* Formal lattice order: FAIL(3) > OK(2) > HALT(1) > NATV(0). */
static int
lattice_join(int a, int b)
{
	return a > b ? a : b;
}

static void
test_report_suite(const char *tmp)
{
	static const char *const state_body[4] = {
		"NATV: native\n",
		"HALT: halted\n",
		"PASS: active\n",
		"ERROR: broke\n",
	};
	static const int state_rc[4] = { 0, 0, 0, 1 };
	static const char *const state_tag[4] = {
		"\n[ NATV ] Dock ",
		"\n[ HALT ] Dock ",
		"\n[  OK  ] Dock ",
		"\n[ FAIL ] Dock ",
	};
	static const struct {
		const char *body;
		int rc_val;
		int want_rc;
		const char *tag;
	} single[] = {
		{ "PASS: ready\n", 0, 0, "\n[  OK  ] job " },
		{ "HALT: stopped\n", 0, 0, "\n[ HALT ] job " },
		{ "OFF: legacy\n", 0, 0, "\n[ HALT ] job " },
		{ "NATV: native\n", 0, 0, "\n[ NATV ] job " },
		{ "PASS: a\nNATV: b\n", 0, 0, "\n[ NATV ] job " },
		{ "PASS: a\nHALT: b\n", 0, 0, "\n[ HALT ] job " },
		{ "PASS: a\nERROR: harmless\n", 0, 0, "\n[  OK  ] job " },
		{ "", 0, 1, "\n[ FAIL ] job " },
		{ "PASS: ready\n", 1, 1, "\n[ FAIL ] job " },
		{ "PASS: ready\n", 2, 1, "\n[ FAIL ] job " },
		{ "NATV: native\n", 1, 1, "\n[ FAIL ] job " },
		{ "HALT: halted\n", 1, 1, "\n[ FAIL ] job " },
	};
	char dir[PATH_MAX], rcs[16], *out = NULL;
	int s0, s1, s2;
	size_t i;

	snprintf(dir, sizeof(dir), "%s/rep", tmp);
	test_mkdir_p(dir);

	/* Single-row classification matrix (0 forks). */
	for (i = 0; i < TEST_LEN(single); i++) {
		struct mkd_report rep;
		char *av[2] = { "job", "job" };
		int rc;

		mkd_report_init(&rep);
		rep.colour = 0;
		rep.rss_fn = mock_rss_fn;
		test_write_textf(dir, "job", single[i].body);
		snprintf(rcs, sizeof(rcs), "%d\n", single[i].rc_val);
		test_write_textf(dir, "job.rc", rcs);
		rc = run_report_mem(&rep, dir, 2, av, &out);
		CHECK(rc == single[i].want_rc && strstr(out, single[i].tag));
		free(out);
		mkd_report_free(&rep);
	}

	/* Error line prioritization: ERROR: beats earlier '0 unavailable'. */
	{
		struct mkd_report rep;
		char *av[2] = { "Panel", "job" };

		mkd_report_init(&rep);
		rep.colour = 0;
		rep.rss_fn = mock_rss_fn;
		test_write_textf(dir, "job",
		                 "5 apps checked, 0 unavailable.\n"
		                 "ERROR: actual failure\n");
		test_write_textf(dir, "job.rc", "1\n");
		CHECK(run_report_mem(&rep, dir, 2, av, &out) == 1 &&
		      strstr(out, "actual failure") &&
		      !strstr(out, "0 unavailable"));
		free(out);
		mkd_report_free(&rep);
	}

	/* Exhaustive 4^3 = 64 Dock rollup lattice (FAIL > OK > HALT > NATV).
	 */
	for (s0 = 0; s0 < 4; s0++) {
		for (s1 = 0; s1 < 4; s1++) {
			for (s2 = 0; s2 < 4; s2++) {
				struct mkd_report rep;
				int want =
					lattice_join(lattice_join(s0, s1), s2);
				char *av[11] = { "Dock",        "-",
				                 "--",          "Background",
				                 "dock-bg",     "--",
				                 "Finder icon", "dock-fi",
				                 "--",          "Trash icon",
				                 "dock-ti" };
				int rc;

				test_write_textf(dir, "dock-bg",
				                 state_body[s0]);
				snprintf(rcs, sizeof(rcs), "%d\n",
				         state_rc[s0]);
				test_write_textf(dir, "dock-bg.rc", rcs);
				test_write_textf(dir, "dock-fi",
				                 state_body[s1]);
				snprintf(rcs, sizeof(rcs), "%d\n",
				         state_rc[s1]);
				test_write_textf(dir, "dock-fi.rc", rcs);
				test_write_textf(dir, "dock-ti",
				                 state_body[s2]);
				snprintf(rcs, sizeof(rcs), "%d\n",
				         state_rc[s2]);
				test_write_textf(dir, "dock-ti.rc", rcs);

				mkd_report_init(&rep);
				rep.colour = 0;
				rep.rss_fn = mock_rss_fn;
				rc = run_report_mem(&rep, dir, 11, av, &out);
				CHECKF(rc == (want == 3),
				       "dock(%d,%d,%d) rc=%d want=%d", s0, s1,
				       s2, rc, want == 3);
				CHECKF(strstr(out, state_tag[want]) != NULL,
				       "dock(%d,%d,%d) out=%s", s0, s1, s2,
				       out);
				free(out);
				mkd_report_free(&rep);
			}
		}
	}

	/* Mock RSS caching & mkd_report_realtime (0 /bin/ps spawns). */
	{
		struct mkd_report rep;
		char pids[32];
		size_t len = 0;
		char *av[5] = { "Panel", "-", "pid", pids, "self" };

		snprintf(pids, sizeof(pids), "%d", (int)getpid());
		mock_rss_calls = 0;
		mkd_report_init(&rep);
		rep.colour = 0;
		rep.rss_fn = mock_rss_fn;
		CHECK(run_report_mem(&rep, dir, 5, av, &out) == 0 &&
		      strstr(out, "10.0 MB") && mock_rss_calls == 1);
		free(out);
		/* Second row for same PID hits cache (mock_rss_calls stays 1).
		 */
		CHECK(run_report_mem(&rep, dir, 5, av, &out) == 0 &&
		      mock_rss_calls == 1);
		free(out);
		rep.out = open_memstream(&out, &len);
		CHECK(rep.out && mkd_report_realtime(&rep, mkd_now_ms()) == 0);
		CHECK(fclose(rep.out) == 0 && strstr(out, "realtime") &&
		      strstr(out, "10.0 MB"));
		free(out);
	}
}

/* =========================================================================
 * 7. theme.c pure resolution (theme_active, icon_table, kde_resolve_setting)
 * ========================================================================= */

static void
test_theme_pure_suite(const char *tmp)
{
	static const char tag64[65] = "0123456789abcdef0123456789abcdef"
				      "0123456789abcdef0123456789abcdef";
	char tag65[66], home[PATH_MAX], xdg[PATH_MAX], data[PATH_MAX];
	char out[256];
	char *store, *missing, *outside, *bad_nm, *good_nm, *link_nm, *dir_nm;
	char *sdir, *res, *want;
	const char *sdirs[1];

	/* theme_active strictness against MKD_ICON_STORE. */
	memcpy(tag65, tag64, 64);
	tag65[64] = '0';
	tag65[65] = '\0';
	store = pathf("%s/t-store", tmp);
	missing = pathf("%s/t-missing", tmp);
	outside = pathf("%s/t-outside.isdata", tmp);
	test_mkdir_p(store);
	CHECK(setenv("MKD_ICON_STORE", missing, 1) == 0 &&
	      theme_active() == 0);
	CHECK(setenv("MKD_ICON_STORE", store, 1) == 0 && theme_active() == 0);

	bad_nm = pathf("%s/not-a-uuid.isdata", store);
	test_write_text(bad_nm, "x");
	CHECK(setxattr(bad_nm, "org.makde.icon-theme", tag64, 64, 0,
	               XATTR_NOFOLLOW) == 0 &&
	      theme_active() == 0);

	test_write_text(outside, "x");
	CHECK(setxattr(outside, "org.makde.icon-theme", tag64, 64, 0,
	               XATTR_NOFOLLOW) == 0);
	link_nm =
		pathf("%s/11111111-2222-3333-4444-555555555555.isdata", store);
	CHECK(symlink(outside, link_nm) == 0 && theme_active() == 0);

	dir_nm =
		pathf("%s/AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE.isdata", store);
	test_mkdir_p(dir_nm);
	CHECK(setxattr(dir_nm, "org.makde.icon-theme", tag64, 64, 0,
	               XATTR_NOFOLLOW) == 0 &&
	      theme_active() == 0);

	good_nm =
		pathf("%s/01234567-89AB-CDEF-0123-456789ABCDEF.isdata", store);
	test_write_text(good_nm, "icon");
	CHECK(theme_active() == 0);
	CHECK(setxattr(good_nm, "org.makde.icon-theme", tag64, 16, 0,
	               XATTR_NOFOLLOW) == 0 &&
	      theme_active() == 0);
	CHECK(setxattr(good_nm, "org.makde.icon-theme", tag65, 65, 0,
	               XATTR_NOFOLLOW) == 0 &&
	      theme_active() == 0);
	CHECK(setxattr(good_nm, "org.makde.icon-theme", tag64, 64, 0,
	               XATTR_NOFOLLOW) == 0 &&
	      theme_active() == 1);
	CHECK(removexattr(good_nm, "org.makde.icon-theme", XATTR_NOFOLLOW) ==
	              0 &&
	      theme_active() == 0);
	unsetenv("MKD_ICON_STORE");
	free(store);
	free(missing);
	free(outside);
	free(bad_nm);
	free(good_nm);
	free(link_nm);
	free(dir_nm);

	/* mkd_resolve_icon_table precedence. */
	sdir = pathf("%s/t-search", tmp);
	sdirs[0] = sdir;
	CHECK(setenv("THEME", "/custom/theme.tsv", 1) == 0);
	res = mkd_resolve_icon_table(tmp, "breeze", sdirs, 1);
	CHECK(res && !strcmp(res, "/custom/theme.tsv"));
	free(res);
	unsetenv("THEME");
	want = pathf("%s/config/icons.tsv", tmp);
	res = mkd_resolve_icon_table(tmp, NULL, sdirs, 1);
	CHECK(res && !strcmp(res, want));
	free(res);
	free(want);
	test_write_textf(sdir, "themes/breeze.tsv", "place\tfolder\tred\n");
	want = pathf("%s/themes/breeze.tsv", sdir);
	res = mkd_resolve_icon_table(tmp, "breeze", sdirs, 1);
	CHECK(res && !strcmp(res, want));
	free(res);
	free(want);
	test_write_textf(sdir, "config/breeze.tsv", "place\tfolder\tred\n");
	want = pathf("%s/config/breeze.tsv", sdir);
	res = mkd_resolve_icon_table(tmp, "breeze", sdirs, 1);
	CHECK(res && !strcmp(res, want));
	free(res);
	free(want);
	test_write_textf(tmp, "themes/breeze.tsv", "place\tfolder\tred\n");
	want = pathf("%s/themes/breeze.tsv", tmp);
	res = mkd_resolve_icon_table(tmp, "breeze", sdirs, 1);
	CHECK(res && !strcmp(res, want));
	free(res);
	free(want);
	test_write_textf(tmp, "config/breeze.tsv", "place\tfolder\tred\n");
	want = pathf("%s/config/breeze.tsv", tmp);
	res = mkd_resolve_icon_table(tmp, "breeze", sdirs, 1);
	CHECK(res && !strcmp(res, want));
	free(res);
	free(want);
	free(sdir);

	/* mkd_kde_resolve_setting precedence. */
	snprintf(home, sizeof(home), "%s/ts-home", tmp);
	snprintf(xdg, sizeof(xdg), "%s/ts-xdg", tmp);
	snprintf(data, sizeof(data), "%s/ts-data", tmp);
	clear_path_env();
	CHECK(setenv("HOME", home, 1) == 0 &&
	      setenv("XDG_DATA_HOME", xdg, 1) == 0 &&
	      setenv("MKD_DATA_DIR", data, 1) == 0);
	test_write_textf(home, ".config/makde/config.json",
	                 "{\"theme\":\"test\"}\n");
	test_write_textf(home, ".config/makde/themes/test.json",
	                 "{\"lookAndFeel\":\"org.test.lnf\","
	                 "\"plasmaTheme\":\"test-plasma\","
	                 "\"colorScheme\":\"TestScheme\","
	                 "\"iconTheme\":\"test-icons\"}\n");
	CHECK(mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme", "name",
	                              "oxygen", out, sizeof(out)) &&
	      !strcmp(out, "test-plasma"));
	CHECK(mkd_kde_resolve_setting("MKD_ICON_THEME", "kdeglobals][Icons",
	                              "Theme", "oxygen", out, sizeof(out)) &&
	      !strcmp(out, "test-icons"));
	CHECK(mkd_kde_resolve_setting("MKD_COLOR_SCHEME",
	                              "kdeglobals][General", "ColorScheme",
	                              "Oxygen", out, sizeof(out)) &&
	      !strcmp(out, "TestScheme"));
	test_write_textf(xdg,
	                 "plasma/look-and-feel/org.test.lnf/contents/defaults",
	                 "[plasmarc][Theme]\nname=lnf-plasma\n");
	test_write_textf(home, ".config/makde/themes/test.json",
	                 "{\"lookAndFeel\":\"org.test.lnf\"}\n");
	CHECK(mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme", "name",
	                              "oxygen", out, sizeof(out)) &&
	      !strcmp(out, "lnf-plasma"));
	test_write_textf(
		data, "kde/plasma/look-and-feel/org.kde.ov/contents/defaults",
		"[plasmarc][Theme]\nname=ov-plasma\n");
	CHECK(setenv("MKD_LOOK_AND_FEEL", "org.kde.ov", 1) == 0);
	CHECK(mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme", "name",
	                              "oxygen", out, sizeof(out)) &&
	      !strcmp(out, "ov-plasma"));
	CHECK(setenv("MKD_THEME", "env-plasma", 1) == 0);
	CHECK(mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme", "name",
	                              "oxygen", out, sizeof(out)) &&
	      !strcmp(out, "env-plasma"));
	clear_path_env();
}

/* =========================================================================
 * 8. icon-theme.c: Freedesktop 0.13 lattice, cycle safety & concurrency
 * ========================================================================= */

struct it_par_ctx {
	const struct icon_theme_store *st;
	char paths[16][PATH_MAX];
	int ok[16];
};

static void
it_par_worker(void *raw, size_t idx)
{
	struct it_par_ctx *c = raw;

	c->ok[idx] = icon_theme_lookup(c->st, "editor", 32, 1, c->paths[idx],
	                               sizeof(c->paths[idx]));
}

static void
test_icon_theme_suite(const char *tmp)
{
	char root[PATH_MAX], out[PATH_MAX], dir[PATH_MAX];
	struct icon_theme_store *st;
	struct it_par_ctx pctx;
	size_t i;

	snprintf(root, sizeof(root), "%s/it", tmp);
	test_write_textf(root, "child/index.theme",
	                 "[Icon Theme]\nName=Child\nInherits=parent\n"
	                 "Directories=16x16/apps,32x32/apps,scalable/apps,"
	                 "22x22@2/apps\n"
	                 "[16x16/apps]\nSize=16\nType=Fixed\n"
	                 "[32x32/apps]\nSize=32\nType=Threshold\nThreshold=2\n"
	                 "[scalable/apps]\nSize=48\nType=Scalable\n"
	                 "MinSize=40\nMaxSize=256\n"
	                 "[22x22@2/apps]\nSize=22\nScale=2\nType=Fixed\n");
	test_write_textf(root, "parent/index.theme",
	                 "[Icon Theme]\nName=Parent\n"
	                 "Directories=22x22/status\n"
	                 "[22x22/status]\nSize=22\nType=Fixed\n");
	test_write_textf(root, "hicolor/index.theme",
	                 "[Icon Theme]\nName=Hicolor\n"
	                 "Directories=48x48/apps\n"
	                 "[48x48/apps]\nSize=48\nType=Fixed\n");
	test_write_textf(root, "oxygen/index.theme",
	                 "[Icon Theme]\nName=Oxygen\n"
	                 "Directories=22x22/status\n"
	                 "[22x22/status]\nSize=22\nType=Fixed\n");
	test_write_textf(root, "child/16x16/apps/editor.png", "p");
	test_write_textf(root, "child/32x32/apps/editor.png", "p");
	test_write_textf(root, "child/scalable/apps/editor.svg", "<svg/>");
	test_write_textf(root, "child/22x22@2/apps/editor.png", "p");
	test_write_textf(root, "parent/22x22/status/battery-low-symbolic.svg",
	                 "<svg/>");
	test_write_textf(root, "parent/22x22/status/battery.png", "p");
	test_write_textf(root, "hicolor/48x48/apps/viewer.png", "p");
	test_write_textf(root, "oxygen/22x22/status/fallback.svgz", "gz");

	/* Extension preference: png > svg > svgz in same dir. */
	test_write_textf(root, "child/16x16/apps/ext.png", "p");
	test_write_textf(root, "child/16x16/apps/ext.svg", "s");
	test_write_textf(root, "child/16x16/apps/ext.svgz", "z");

	st = icon_theme_new();
	icon_theme_add(st, root, 0);
	CHECK(icon_theme_load(st, "child") == 1);
	icon_theme_finish(st, 1);

	/* Fixed exact, Threshold +/-2, Scalable 40..256, closest-distance, 2x.
	 */
	CHECK(icon_theme_lookup(st, "editor", 16, 1, out, sizeof(out)) &&
	      strstr(out, "/child/16x16/apps/editor.png"));
	CHECK(icon_theme_lookup(st, "editor", 33, 1, out, sizeof(out)) &&
	      strstr(out, "/child/32x32/apps/editor.png"));
	CHECK(icon_theme_lookup(st, "editor", 128, 1, out, sizeof(out)) &&
	      strstr(out, "/child/scalable/apps/editor.svg"));
	CHECK(icon_theme_lookup(st, "editor", 20, 1, out, sizeof(out)) &&
	      strstr(out, "/child/16x16/apps/editor.png"));
	CHECK(icon_theme_lookup(st, "editor", 22, 2, out, sizeof(out)) &&
	      strstr(out, "/child/22x22@2/apps/editor.png"));
	CHECK(icon_theme_lookup(st, "ext", 16, 1, out, sizeof(out)) &&
	      strstr(out, "/child/16x16/apps/ext.png"));

	/* -symbolic dash-truncation priority, hicolor & oxygen termination. */
	CHECK(icon_theme_lookup(st, "battery-low-symbolic", 22, 1, out,
	                        sizeof(out)) &&
	      strstr(out, "/parent/22x22/status/battery-low-symbolic.svg"));
	CHECK(icon_theme_lookup(st, "battery-critical-symbolic", 22, 1, out,
	                        sizeof(out)) &&
	      strstr(out, "/parent/22x22/status/battery.png"));
	CHECK(icon_theme_lookup(st, "viewer", 48, 1, out, sizeof(out)) &&
	      strstr(out, "/hicolor/48x48/apps/viewer.png"));
	CHECK(icon_theme_lookup(st, "fallback", 22, 1, out, sizeof(out)) &&
	      strstr(out, "/oxygen/22x22/status/fallback.svgz"));
	CHECK(!icon_theme_lookup(st, "missing-icon", 22, 1, out, sizeof(out)));
	icon_theme_free(st);

	/* Cycle-safe Inherits DAG (cyc-a -> cyc-b -> cyc-a) terminates
	 * cleanly. */
	test_write_textf(
		root, "cyc-a/index.theme",
		"[Icon Theme]\nName=A\nInherits=cyc-b, cyc-a\n"
		"Directories=16x16/a\n[16x16/a]\nSize=16\nType=Fixed\n");
	test_write_textf(
		root, "cyc-b/index.theme",
		"[Icon Theme]\nName=B\nInherits=cyc-a\n"
		"Directories=16x16/b\n[16x16/b]\nSize=16\nType=Fixed\n");
	test_write_textf(root, "cyc-b/16x16/b/loop.svg", "<svg/>");
	st = icon_theme_new();
	snprintf(dir, sizeof(dir), "%s/cyc-a/", root);
	icon_theme_add(st, dir, 1);
	CHECK(icon_theme_load(st, dir) == 1);
	icon_theme_finish(st, 0);
	CHECK(icon_theme_lookup(st, "loop", 16, 1, out, sizeof(out)) &&
	      strstr(out, "/cyc-b/16x16/b/loop.svg"));
	CHECK(icon_theme_lookup(st, "fallback", 22, 1, out, sizeof(out)) &&
	      strstr(out, "/oxygen/22x22/status/fallback.svgz"));
	icon_theme_free(st);

	/* Concurrent dispatch_apply_f over cold unscanned directories. */
	st = icon_theme_new();
	icon_theme_add(st, root, 0);
	CHECK(icon_theme_load(st, "child") == 1);
	memset(&pctx, 0, sizeof(pctx));
	pctx.st = st;
	dispatch_apply_f(
		16, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
		&pctx, it_par_worker);
	for (i = 0; i < 16; i++)
		CHECK(pctx.ok[i] == 1 &&
		      !strcmp(pctx.paths[i], pctx.paths[0]) &&
		      strstr(pctx.paths[i], "/child/32x32/apps/editor.png"));
	icon_theme_free(st);
}

/* =========================================================================
 * 9. config.c: mkd_json_decode / mkd_json_encode round-trip & rejection
 * ========================================================================= */

static void
test_config_json_suite(const char *tmp)
{
	static const char *const bad_json[] = {
		"",
		"   ",
		"{} trailing",
		"[1,]",
		"{\"a\":1,}",
		"{a:1}",
		"{\"a\"}",
		"\"unclosed",
		"\"bad\\q\"",
		"\"bad\\u123\"",
		"\"\\uDC00\"",
		"\"\\uD800\"",
		"\"\\uD800\\u0041\"",
		"\"raw\001ctrl\"",
		"01",
		"-",
		"1.",
		"1e",
		"NaN",
		"Infinity",
		"[1 2]",
		"{\"a\":1 \"b\":2}",
		"tru",
		"fals",
		"nul",
	};
	static const char *sample =
		"{\"z\":true,\"a\":false,\"n\":null,\"num\":-42.5,"
		"\"exp\":1.25e2,\"arr\":[0,1,[],{}],"
		"\"str\":\"hi\\n\\t\\\"\\\\\\/\\b\\f\\r\\u0001\\u00e9"
		"\\uD83D\\uDE00\"}";
	struct mkd_sb sb1 = { 0 }, sb2 = { 0 };
	CFTypeRef v1, v2;
	CFMutableDictionaryRef doc = NULL;
	char deep[200], buf[128], err[128], cfg_dir[PATH_MAX];
	size_t i;

	/* Round-trip idempotence & sorted-key canonicalization. */
	v1 = mkd_json_decode(sample);
	CHECK(v1 != NULL);
	mkd_json_encode(v1, &sb1, 0);
	CHECK(sb1.data != NULL);
	v2 = mkd_json_decode(sb1.data);
	CHECK(v2 != NULL);
	mkd_json_encode(v2, &sb2, 0);
	CHECK(sb2.data && !strcmp(sb1.data, sb2.data));
	CHECK(mkd_json_bool(v2, "z", 0) == 1 &&
	      mkd_json_bool(v2, "a", 1) == 0 &&
	      mkd_json_bool(v2, "missing", 1) == 1);
	CHECK(mkd_json_str(v2, "str", buf, sizeof(buf)) &&
	      strstr(buf, "\xC3\xA9") && strstr(buf, "\xF0\x9F\x98\x80"));
	CFRelease(v1);
	CFRelease(v2);
	mkd_sb_free(&sb1);
	mkd_sb_free(&sb2);

	/* Malformed JSON rejection + recursion depth limit (> 64). */
	CHECK(mkd_json_decode(NULL) == NULL);
	for (i = 0; i < TEST_LEN(bad_json); i++) {
		v1 = mkd_json_decode(bad_json[i]);
		CHECKF(v1 == NULL, "accepted bad json[%zu]: %s", i,
		       bad_json[i]);
	}
	memset(deep, '[', 70);
	memset(deep + 70, ']', 70);
	deep[140] = '\0';
	CHECK(mkd_json_decode(deep) == NULL);

	/* mkd_config_load / save / icons_enabled round-trip & corrupt file. */
	snprintf(cfg_dir, sizeof(cfg_dir), "%s/cfg-json", tmp);
	CHECK(mkd_config_load(cfg_dir, &doc, err, sizeof(err)) == 0 && doc);
	mkd_json_set_str(doc, "theme", "nordic");
	CHECK(mkd_config_save(cfg_dir, doc) == 0);
	CFRelease(doc);
	doc = NULL;
	CHECK(mkd_config_load(cfg_dir, &doc, err, sizeof(err)) == 1 && doc);
	CHECK(mkd_json_str(doc, "theme", buf, sizeof(buf)) &&
	      !strcmp(buf, "nordic"));
	CFRelease(doc);
	CHECK(mkd_config_icons_enabled(cfg_dir) == 0);
	CHECK(mkd_config_set_icons_enabled(cfg_dir, 1) == 0 &&
	      mkd_config_icons_enabled(cfg_dir) == 1);
	CHECK(mkd_config_set_icons_enabled(cfg_dir, 0) == 0 &&
	      mkd_config_icons_enabled(cfg_dir) == 0);

	test_write_textf(cfg_dir, "config.json", "{corrupt");
	doc = NULL;
	CHECK(mkd_config_load(cfg_dir, &doc, err, sizeof(err)) == -1 &&
	      doc == NULL);
}

/* =========================================================================
 * 10. bundle.c: MK4B security parser & unpacker suite
 * ========================================================================= */

struct mk4b_ent_in {
	const char *path;
	size_t path_len;
	uint32_t mode;
	const void *data;
	size_t data_len;
};

static void
put_be(unsigned char *p, int n, uint64_t v)
{
	while (n--) {
		p[n] = (unsigned char)v;
		v >>= 8;
	}
}

static unsigned char *
build_mk4b(const struct mk4b_ent_in *ents, size_t nents, size_t extra_raw,
           size_t *out_len, char want_hex[65])
{
	struct mkd_sb raw = { 0 };
	unsigned char eh[MK4B_ENT], *out;
	char h[65];
	size_t i, cap, cl;

	for (i = 0; i < nents; i++) {
		put_be(eh, 2, ents[i].path_len);
		put_be(eh + 2, 4, ents[i].mode);
		put_be(eh + 6, 8, ents[i].data_len);
		mkd_sb_add(&raw, eh, MK4B_ENT);
		mkd_sb_add(&raw, ents[i].path, ents[i].path_len);
		mkd_sb_add(&raw, ents[i].data, ents[i].data_len);
	}
	for (i = 0; i < extra_raw; i++)
		mkd_sb_addc(&raw, 'X');
	mkd_sha256_bytes(raw.data, raw.len, h);
	if (want_hex)
		memcpy(want_hex, h, 65);
	cap = raw.len + (raw.len / 8) + 4096;
	out = emalloc(MK4B_HDR + cap);
	cl = compression_encode_buffer(out + MK4B_HDR, cap,
	                               (const uint8_t *)raw.data, raw.len,
	                               NULL, COMPRESSION_LZFSE);
	CHECK(cl > 0);
	memcpy(out, "MK4B", 4);
	put_be(out + 4, 4, MK4B_VER);
	for (i = 0; i < 32; i++) {
		unsigned hi = h[2 * i] >= 'a' ?
		                      (unsigned)(h[2 * i] - 'a' + 10) :
		                      (unsigned)(h[2 * i] - '0');
		unsigned lo = h[2 * i + 1] >= 'a' ?
		                      (unsigned)(h[2 * i + 1] - 'a' + 10) :
		                      (unsigned)(h[2 * i + 1] - '0');
		out[8 + i] = (unsigned char)((hi << 4) | lo);
	}
	put_be(out + 40, 8, raw.len);
	put_be(out + 48, 4, nents);
	mkd_sb_free(&raw);
	*out_len = MK4B_HDR + cl;
	return out;
}

static void
test_bundle_mk4b_suite(const char *tmp)
{
	static const struct mk4b_ent_in good_ents[2] = {
		{ "build/tool", 10, 0755, "EXEC", 4 },
		{ "config/panel.json", 17, 0644, "{}\n", 3 },
	};
	static const char *const bad_paths[] = {
		"../escape", "a/../b", "./dot", "/etc/passwd", "dir/", "",
		"a//b",      "..",     "."
	};
	char want_hex[65], got_hex[65], dst[PATH_MAX], buf[64],
		cache[PATH_MAX];
	unsigned char *pkg, *mut;
	struct stat st;
	size_t len = 0, i;

	/* Valid bundle validates and unpacks with exact bytes & permissions.
	 */
	pkg = build_mk4b(good_ents, 2, 0, &len, want_hex);
	snprintf(dst, sizeof(dst), "%s/mk4b-ok", tmp);
	CHECK(mk4b_validate_and_unpack(pkg, len, dst, got_hex) == 0);
	CHECK(!strcmp(got_hex, want_hex));
	snprintf(buf, sizeof(buf), "%s/build/tool", dst);
	CHECK(lstat(buf, &st) == 0 && (st.st_mode & 0777) == 0755);
	test_read_buf(buf, buf, sizeof(buf));
	CHECK(!strcmp(buf, "EXEC"));
	CHECK(test_is_filef(dst, "config/panel.json"));

	/* Truncated headers, bad magic/version, zero/max rawlen, zero count.
	 */
	CHECK(mk4b_validate_and_unpack(NULL, len, NULL, NULL) == -1);
	for (i = 0; i < MK4B_HDR; i++)
		CHECK(mk4b_validate_and_unpack(pkg, i, NULL, NULL) == -1);

	mut = emalloc(len);
	memcpy(mut, pkg, len);
	mut[3] = 'X';
	CHECK(mk4b_validate_and_unpack(mut, len, NULL, NULL) == -1);
	memcpy(mut, pkg, len);
	put_be(mut + 4, 4, MK4B_VER + 1);
	CHECK(mk4b_validate_and_unpack(mut, len, NULL, NULL) == -1);
	memcpy(mut, pkg, len);
	put_be(mut + 40, 8, 0);
	CHECK(mk4b_validate_and_unpack(mut, len, NULL, NULL) == -1);
	memcpy(mut, pkg, len);
	put_be(mut + 40, 8, MK4B_MAX + 1u);
	CHECK(mk4b_validate_and_unpack(mut, len, NULL, NULL) == -1);
	memcpy(mut, pkg, len);
	put_be(mut + 48, 4, 0);
	CHECK(mk4b_validate_and_unpack(mut, len, NULL, NULL) == -1);

	/* SHA-256 bit flip & corrupt/truncated LZFSE payload. */
	memcpy(mut, pkg, len);
	mut[15] ^= 0x01u;
	CHECK(mk4b_validate_and_unpack(mut, len, NULL, NULL) == -1);
	memcpy(mut, pkg, len);
	mut[MK4B_HDR + (len - MK4B_HDR) / 2] ^= 0xffu;
	CHECK(mk4b_validate_and_unpack(mut, len, NULL, NULL) == -1);
	CHECK(mk4b_validate_and_unpack(pkg, MK4B_HDR + 1, NULL, NULL) == -1);
	free(mut);
	free(pkg);

	/* Trailing raw bytes after declared entries must be rejected. */
	pkg = build_mk4b(good_ents, 2, 1, &len, NULL);
	CHECK(mk4b_validate_and_unpack(pkg, len, NULL, NULL) == -1);
	free(pkg);

	/* Traversal & NUL rejection in both mk4b_relpath_ok and full unpack.
	 */
	for (i = 0; i < TEST_LEN(bad_paths); i++) {
		struct mk4b_ent_in e = { bad_paths[i], strlen(bad_paths[i]),
		                         0644, "x", 1 };
		CHECK(!mk4b_relpath_ok(e.path, e.path_len));
		pkg = build_mk4b(&e, 1, 0, &len, NULL);
		CHECK(mk4b_validate_and_unpack(pkg, len, dst, NULL) == -1);
		free(pkg);
	}
	{
		static const char nul_p[5] = { 'a', '/', 'b', '\0', 'c' };
		struct mk4b_ent_in e = { nul_p, 5, 0644, "x", 1 };
		CHECK(!mk4b_relpath_ok(nul_p, 5));
		pkg = build_mk4b(&e, 1, 0, &len, NULL);
		CHECK(mk4b_validate_and_unpack(pkg, len, dst, NULL) == -1);
		free(pkg);
	}

	/* mkd_bundle_prune removes inactive runtime-* and keeps current rn. */
	snprintf(cache, sizeof(cache), "%s/mk4b-cache", tmp);
	test_write_textf(cache, "runtime-0000000000000001/old", "1");
	test_write_textf(cache, "runtime-0000000000000002/keep", "2");
	mkd_bundle_prune(cache, "runtime-0000000000000002");
	CHECK(test_absentf(cache, "runtime-0000000000000001") &&
	      test_is_filef(cache, "runtime-0000000000000002/keep"));
}

/* =========================================================================
 * 11. src/mkd.c: pure mkd_cli_parse / mkd_cli_parse_free proof (0 forks)
 * ========================================================================= */

static int
parse_eq(const struct cli_parse *a, const struct cli_parse *b)
{
	int k;
	size_t i;

	if (a->nacts != b->nacts || a->want_help != b->want_help ||
	    a->verbose != b->verbose || a->htargets.n != b->htargets.n)
		return 0;
	for (i = 0; i < a->htargets.n; i++)
		if (strcmp(a->htargets.v[i], b->htargets.v[i]))
			return 0;
	for (k = 0; k < a->nacts; k++) {
		if (a->acts[k].kind != b->acts[k].kind ||
		    a->acts[k].no_reload != b->acts[k].no_reload ||
		    a->acts[k].args.n != b->acts[k].args.n)
			return 0;
		for (i = 0; i < a->acts[k].args.n; i++)
			if (strcmp(a->acts[k].args.v[i], b->acts[k].args.v[i]))
				return 0;
	}
	return 1;
}

static int
run_parse(struct cli_parse *cp, char *err, size_t err_sz, ...)
{
	char *av[24];
	int ac = 0;
	const char *a;
	va_list ap;

	av[ac++] = "mkd";
	va_start(ap, err_sz);
	while (ac < 24 && (a = va_arg(ap, const char *)))
		av[ac++] = (char *)a;
	va_end(ap);
	return mkd_cli_parse(ac, av, cp, err, err_sz);
}

static void
check_parse_equiv(char *const a1[], int n1, char *const a2[], int n2)
{
	struct cli_parse p1, p2;
	char e1[256], e2[256];
	int r1, r2;

	r1 = mkd_cli_parse(n1, (char **)a1, &p1, e1, sizeof(e1));
	r2 = mkd_cli_parse(n2, (char **)a2, &p2, e2, sizeof(e2));
	CHECK(r1 == 0 && r2 == 0 && parse_eq(&p1, &p2));
	mkd_cli_parse_free(&p1);
	mkd_cli_parse_free(&p2);
}

static void
test_mkd_cli_parse_suite(void)
{
	static const char *const good_size[] = { "20", "48", "256" };
	static const char *const bad_size[] = { "19",  "257", "0",   "-1",  "",
	                                        "abc", "20x", " 20", "20.5" };
	static const char *const good_blur[] = { "0", "7", "15" };
	static const char *const bad_blur[] = { "-1", "16", "on", "1.5", "" };
	static const char *const good_noise[] = { "0", "5", "14" };
	static const char *const bad_noise[] = { "-1", "15", "0x1", "abc" };
	static const char *const bad_con[] = { "2", "on", "true", "bogus" };
	static const char *const bad_c3[][3] = {
		{ "-0.1", "1", "1" }, { "1", "10.1", "1" },
		{ "1", "1", "nan" },  { "inf", "1", "1" },
		{ "0x1", "1", "1" },  { " 1", "1", "1" },
	};
	static const char *const bad_toggles[] = { "",     "on",    "off",
	                                           "true", "false", "2",
	                                           "-1",   "1x" };
	static const char *const p_conflicts[][3] = {
		{ "-pm", "1", NULL },  { "-mp", "1", NULL },
		{ "-pd", "1", NULL },  { "-dp", "1", NULL },
		{ "-pmd", "1", NULL }, { "-pfbm", "1", NULL },
	};
	struct cli_parse cp;
	char err[256];
	size_t i;
	int tv = -1;

	/* mkd_parse_toggle strictness. */
	CHECK(mkd_parse_toggle("1", &tv) && tv == 1);
	CHECK(mkd_parse_toggle("0", &tv) && tv == 0);
	CHECK(!mkd_parse_toggle(NULL, &tv));
	for (i = 0; i < TEST_LEN(bad_toggles); i++)
		CHECK(!mkd_parse_toggle(bad_toggles[i], &tv));

	/* Empty args -> rc 2. */
	CHECK(run_parse(&cp, err, sizeof(err), NULL) == 2 && !err[0]);
	mkd_cli_parse_free(&cp);

	/* Grammar completeness: top-level actions, modules, help targets. */
	CHECK(run_parse(&cp, err, sizeof(err), "1", NULL) == 0 &&
	      cp.nacts == 1 && cp.acts[0].kind == CK_ALL &&
	      !strcmp(cp.acts[0].args.v[0], "1"));
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "0", NULL) == 0 &&
	      cp.nacts == 1 && cp.acts[0].kind == CK_ALL &&
	      !strcmp(cp.acts[0].args.v[0], "0"));
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-s", NULL) == 0 &&
	      cp.nacts == 1 && cp.acts[0].kind == CK_ALL &&
	      !strcmp(cp.acts[0].args.v[0], "-s"));
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-b", "1", "-p", "42", NULL) ==
	              0 &&
	      cp.nacts == 1 && cp.acts[0].kind == CK_BUTTONS &&
	      cp.acts[0].args.n == 3 && !strcmp(cp.acts[0].args.v[2], "42"));
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-b", "1", "-p", "0", NULL) ==
	              0 &&
	      cp.nacts == 2 && cp.acts[0].kind == CK_BUTTONS &&
	      cp.acts[1].kind == CK_PANEL);
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-b", "1", "-p0", NULL) == 2 &&
	      strstr(err, "valid PID"));
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-b", "1", "-p", "abc", NULL) ==
	              2 &&
	      strstr(err, "valid PID"));
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-t", "-i", "1", NULL) == 0 &&
	      cp.nacts == 1 && cp.acts[0].kind == CK_ICONS);
	mkd_cli_parse_free(&cp);

	/* Bundling commutativity proofs. */
	{
		char *a1[] = { "mkd", "-vh" }, *a2[] = { "mkd", "-v", "-h" };
		char *b1[] = { "mkd", "-tih" },
		     *b2[] = { "mkd", "-t", "-i", "-h" };
		char *c1[] = { "mkd", "-ps" }, *c2[] = { "mkd", "-p", "-s" };
		char *d1[] = { "mkd", "-pn", "size", "48" },
		     *d2[] = { "mkd", "-p", "size", "48", "-n" };
		char *e1[] = { "mkd", "-md", "1" },
		     *e2[] = { "mkd", "-m", "1", "-d", "1" };
		char *f1[] = { "mkd", "-v", "-b", "0" },
		     *f2[] = { "mkd", "-vb", "0" };

		check_parse_equiv(a1, 2, a2, 3);
		check_parse_equiv(b1, 2, b2, 4);
		check_parse_equiv(c1, 2, c2, 3);
		check_parse_equiv(d1, 4, d2, 5);
		check_parse_equiv(e1, 3, e2, 5);
		check_parse_equiv(f1, 4, f2, 3);
	}

	/* Exact numeric & enum boundaries for panel settings. */
	for (i = 0; i < TEST_LEN(good_size); i++) {
		CHECK(run_parse(&cp, err, sizeof(err), "-p", "size",
		                good_size[i], NULL) == 0);
		mkd_cli_parse_free(&cp);
	}
	for (i = 0; i < TEST_LEN(bad_size); i++) {
		CHECK(run_parse(&cp, err, sizeof(err), "-p", "size",
		                bad_size[i], NULL) == 2);
		mkd_cli_parse_free(&cp);
	}
	for (i = 0; i < TEST_LEN(good_blur); i++) {
		CHECK(run_parse(&cp, err, sizeof(err), "-p", "blur",
		                good_blur[i], NULL) == 0);
		mkd_cli_parse_free(&cp);
	}
	for (i = 0; i < TEST_LEN(bad_blur); i++) {
		CHECK(run_parse(&cp, err, sizeof(err), "-p", "blur",
		                bad_blur[i], NULL) == 2);
		mkd_cli_parse_free(&cp);
	}
	for (i = 0; i < TEST_LEN(good_noise); i++) {
		CHECK(run_parse(&cp, err, sizeof(err), "-p", "noise",
		                good_noise[i], NULL) == 0);
		mkd_cli_parse_free(&cp);
	}
	for (i = 0; i < TEST_LEN(bad_noise); i++) {
		CHECK(run_parse(&cp, err, sizeof(err), "-p", "noise",
		                bad_noise[i], NULL) == 2);
		mkd_cli_parse_free(&cp);
	}
	CHECK(run_parse(&cp, err, sizeof(err), "-p", "contrast", "1", NULL) ==
	      0);
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-p", "contrast", "0", NULL) ==
	      0);
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-p", "contrast", "reset",
	                NULL) == 0);
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-p", "contrast", "0", "1.5",
	                "10", NULL) == 0);
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-p", "contrast", "1", "2",
	                NULL) == 2);
	mkd_cli_parse_free(&cp);
	for (i = 0; i < TEST_LEN(bad_con); i++) {
		CHECK(run_parse(&cp, err, sizeof(err), "-p", "contrast",
		                bad_con[i], NULL) == 2);
		mkd_cli_parse_free(&cp);
	}
	for (i = 0; i < TEST_LEN(bad_c3); i++) {
		CHECK(run_parse(&cp, err, sizeof(err), "-p", "contrast",
		                bad_c3[i][0], bad_c3[i][1], bad_c3[i][2],
		                NULL) == 2);
		mkd_cli_parse_free(&cp);
	}
	CHECK(run_parse(&cp, err, sizeof(err), "-p", "opacity", "adaptive",
	                "floating", "1", "location", "top", NULL) == 0);
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-p", "opacity", "glass",
	                NULL) == 2);
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-p", "floating", "true",
	                NULL) == 2);
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-p", "location", "left",
	                NULL) == 2);
	mkd_cli_parse_free(&cp);

	/* -n restrictions. */
	CHECK(run_parse(&cp, err, sizeof(err), "-pn", "1", NULL) == 2);
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-pn", "size", NULL) == 2);
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-mn", "1", NULL) == 2);
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-n", NULL) == 2);
	mkd_cli_parse_free(&cp);

	/* Panel mutual exclusion in bundles, while 0 / -s bundles work. */
	for (i = 0; i < TEST_LEN(p_conflicts); i++) {
		CHECK(run_parse(&cp, err, sizeof(err), p_conflicts[i][0],
		                p_conflicts[i][1], NULL) == 2 &&
		      strstr(err, "-p cannot be enabled together"));
		mkd_cli_parse_free(&cp);
	}
	CHECK(run_parse(&cp, err, sizeof(err), "-pm", "0", NULL) == 0 &&
	      cp.nacts == 2);
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-pd", "-s", NULL) == 0 &&
	      cp.nacts == 2);
	mkd_cli_parse_free(&cp);
	CHECK(run_parse(&cp, err, sizeof(err), "-pt", "1", NULL) == 2 &&
	      strstr(err, "cannot bundle -t"));
	mkd_cli_parse_free(&cp);
}

/* =========================================================================
 * 12. mkd CLI dispatch, -p forwarding, elevation & child maxrss/capture
 * ========================================================================= */

static int hu_hook_rcs[64];
static int hu_hook_next;
static const char *hu_elev_scenario;
static struct mkd_sb hu_elev_log;

static int
hu_wait_hook(pid_t pid, long *maxrss)
{
	if (pid >= 300000 && pid < 300064) {
		if (maxrss)
			*maxrss = 0;
		return hu_hook_rcs[pid - 300000];
	}
	return mkd_wait(pid, maxrss);
}

static pid_t
hu_panel_items_spawn(char *const argv[], int out_fd, int err_fd,
                     const char *chdir_to)
{
	int ac = 0, rc = 0, slot, j;

	(void)out_fd;
	(void)err_fd;
	(void)chdir_to;
	while (argv[ac])
		ac++;
	if (strstr(argv[0], "/panel-items")) {
		const char *cmd = ac > 1 ? argv[1] : "";
		int start = !strcmp(cmd, "set") ? 4 : 3;

		printf("ARG:%s", cmd);
		for (j = start; j < ac; j++)
			printf("|%s", argv[j]);
		putchar('\n');
		fflush(stdout);
	} else {
		rc = 127;
	}
	slot = hu_hook_next++ & 63;
	hu_hook_rcs[slot] = rc;
	return (pid_t)(300000 + slot);
}

static pid_t
hu_elev_spawn(char *const argv[], int out_fd, int err_fd, const char *chdir_to)
{
	const char *file = argv[0], *call;
	int slot;

	(void)out_fd;
	(void)err_fd;
	(void)chdir_to;
	if (strstr(file, "/build/mkd-root")) {
		CHECK(!strcmp(argv[1], "run") && argv[2] && !argv[3]);
		call = "broker";
	} else if (!strcmp(file, "/usr/bin/sudo")) {
		CHECK(!strcmp(argv[1], "-n") && !strcmp(argv[3], "serve"));
		call = "sudo";
	} else {
		char *expected = pathf("%s/build/mkd-root", root);

		CHECK(!strcmp(file, "/usr/bin/osascript") &&
		      !strcmp(argv[1], "-e") &&
		      strstr(argv[2], "with administrator privileges") &&
		      !strcmp(argv[3], expected) && !strcmp(argv[4], "serve"));
		free(expected);
		call = "prompt";
	}
	mkd_sb_adds(&hu_elev_log, call);
	mkd_sb_addc(&hu_elev_log, '\n');
	slot = hu_hook_next++ & 63;
	hu_hook_rcs[slot] = strcmp(hu_elev_scenario, call) != 0;
	return (pid_t)(300000 + slot);
}

static void
hu_check_elev_attempt(const char *mode, const char *expected, int status)
{
	hu_elev_scenario = mode;
	mkd_sb_free(&hu_elev_log);
	memset(&hu_elev_log, 0, sizeof(hu_elev_log));
	CHECK(elevate_once() == status);
	CHECK(!strcmp(hu_elev_log.data ? hu_elev_log.data : "", expected));
}

static void
test_mkd_elevation(char *tmp)
{
	pid_t (*prev_spawn)(char *const *, int, int, const char *) =
		spawn_proc;
	char *prev_root = root;

	if (geteuid() == 0)
		return;
	root = tmp;
	spawn_proc = hu_elev_spawn;
	CHECK(setenv("MKD_ROOT", tmp, 1) == 0);
	unsetenv("MKD_ROOT_SOCKET");
	unsetenv("MKD_ADMIN_REFUSED");
	hu_check_elev_attempt("broker", "broker\n", 0);
	hu_check_elev_attempt("sudo", "broker\nsudo\n", 0);
	hu_check_elev_attempt("prompt", "broker\nsudo\nprompt\n", 0);
	hu_check_elev_attempt("cancel", "broker\nsudo\nprompt\n", 1);
	CHECK(getenv("MKD_ADMIN_REFUSED") != NULL);
	hu_check_elev_attempt("prompt", "", 1);
	unsetenv("MKD_ADMIN_REFUSED");
	hu_check_elev_attempt("broker", "broker\n", 0);
	mkd_sb_free(&hu_elev_log);
	memset(&hu_elev_log, 0, sizeof(hu_elev_log));
	spawn_proc = prev_spawn;
	root = prev_root;
}

static int
run_cli_captured(const char *mkd_root, int argc, char **argv, char **out,
                 char **err)
{
	static const char *const saved_keys[] = {
		"MKD_ROOT",        "MKD_CONFIG_DIR",  "MKD_DATA_DIR",
		"MKD_ICON_STORE",  "TMPDIR",          "XDG_DATA_HOME",
		"XDG_CONFIG_HOME", "MKD_VENDOR_DIR",  "MKD_VERBOSE",
		"MKD_ROOT_SOCKET", "MKD_RESTART_DIR", "MKD_SELF",
	};
	char *saved_vals[TEST_LEN(saved_keys)];
	char *s_argv0 = argv0, *s_root = root, *s_self = self;
	char *s_ds = dock_state, *s_ps = panel_state, *s_pc = panel_config;
	char *s_set = settings, *s_rtm = rtm;
	int s_verb = verb, p_out[2], p_err[2], so, se, rc;
	size_t i;

	for (i = 0; i < TEST_LEN(saved_keys); i++) {
		const char *v = getenv(saved_keys[i]);
		saved_vals[i] = v ? copy_string(v) : NULL;
	}
	if (mkd_root) {
		char data_dir[PATH_MAX], icon_store[PATH_MAX];

		snprintf(data_dir, sizeof(data_dir), "%s/data", mkd_root);
		snprintf(icon_store, sizeof(icon_store), "%s/icon-store",
		         mkd_root);
		CHECK(setenv("MKD_ROOT", mkd_root, 1) == 0);
		CHECK(setenv("MKD_CONFIG_DIR", mkd_root, 1) == 0);
		CHECK(setenv("MKD_DATA_DIR", data_dir, 1) == 0);
		CHECK(setenv("MKD_ICON_STORE", icon_store, 1) == 0);
		CHECK(setenv("TMPDIR", mkd_root, 1) == 0);
		CHECK(setenv("MKD_SELF", "mkd", 1) == 0);
		unsetenv("XDG_DATA_HOME");
		unsetenv("XDG_CONFIG_HOME");
		unsetenv("MKD_VENDOR_DIR");
		unsetenv("MKD_VERBOSE");
	}
	CHECK(pipe(p_out) == 0 && pipe(p_err) == 0);
	fflush(stdout);
	fflush(stderr);
	so = dup(STDOUT_FILENO);
	se = dup(STDERR_FILENO);
	CHECK(so >= 0 && se >= 0);
	CHECK(dup2(p_out[1], STDOUT_FILENO) >= 0 &&
	      dup2(p_err[1], STDERR_FILENO) >= 0);
	close(p_out[1]);
	close(p_err[1]);

	verb = 0;
	rtm = NULL;
	rc = mkd_main_orig(argc, argv);

	fflush(stdout);
	fflush(stderr);
	CHECK(dup2(so, STDOUT_FILENO) >= 0 && dup2(se, STDERR_FILENO) >= 0);
	close(so);
	close(se);
	*out = read_descriptor(p_out[0], 1);
	*err = read_descriptor(p_err[0], 1);
	close(p_out[0]);
	close(p_err[0]);

	if (root != s_root)
		free(root);
	if (self != s_self)
		free(self);
	if (dock_state != s_ds)
		free(dock_state);
	if (panel_state != s_ps)
		free(panel_state);
	if (panel_config != s_pc)
		free(panel_config);
	if (settings != s_set)
		free(settings);
	argv0 = s_argv0;
	root = s_root;
	self = s_self;
	dock_state = s_ds;
	panel_state = s_ps;
	panel_config = s_pc;
	settings = s_set;
	rtm = s_rtm;
	verb = s_verb;
	for (i = 0; i < TEST_LEN(saved_keys); i++) {
		if (saved_vals[i]) {
			CHECK(setenv(saved_keys[i], saved_vals[i], 1) == 0);
			free(saved_vals[i]);
		} else {
			unsetenv(saved_keys[i]);
		}
	}
	return rc;
}

static void
check_cli(const char *tmp, int want, int argc, char **argv,
          const char *want_out, const char *want_err)
{
	char *out, *err;
	int got = run_cli_captured(tmp, argc, argv, &out, &err);

	CHECKF(got == want, "cmd='%s %s %s' exit=%d want=%d out='%s' err='%s'",
	       argc > 1 && argv[1] ? argv[1] : "",
	       argc > 2 && argv[2] ? argv[2] : "",
	       argc > 3 && argv[3] ? argv[3] : "", got, want, out ? out : "",
	       err ? err : "");
	CHECKF(want_out ? strstr(out, want_out) != NULL : !*out,
	       "out='%s' want='%s'", out ? out : "", want_out ? want_out : "");
	CHECKF(want_err ? strstr(err, want_err) != NULL : !*err,
	       "err='%s' want='%s'", err ? err : "", want_err ? want_err : "");
	free(out);
	free(err);
}

static void
test_mkd_cli_dispatch_suite(const char *tmp, const char *self_bin)
{
	static const struct {
		const char *cmd, *needle;
	} help_cmds[] = {
		{ "1", "usage: mkd [-v] 1\n" },
		{ "0", "usage: mkd [-v] 0\n" },
		{ "-s", "usage: mkd [-v] -s\n" },
		{ "-p", "location         top | bottom" },
		{ "-m", "Applies the active theme to Apple's menu bar" },
		{ "-d", "trash-icon" },
		{ "-f", "folder-previews" },
		{ "-b", "KDE window buttons until logout" },
		{ "-t", "-d DECO" },
	};
	static const struct {
		const char *in, *want;
	} labels[] = {
		{ "finder/folder-previews", "Finder folder previews" },
		{ "dock/background", "Dock background" },
		{ "menu-bar", "Menu bar" },
	};
	static const char *const bad_toggles[] = {
		NULL,  "",   "true", "false", "on", "off",
		"yes", "no", "2",    "01",    " 1",
	};
	static const char *const psets[][4] = {
		{ "opacity", NULL, NULL, NULL },
		{ "opacity", "translucent", NULL, NULL },
		{ "blur", "0", NULL, NULL },
		{ "noise", "3", NULL, NULL },
		{ "contrast", "0", NULL, NULL },
		{ "contrast", "1", NULL, NULL },
		{ "contrast", "reset", NULL, NULL },
		{ "contrast", "0.3", "0.5", "1.9" },
		{ "size", "64", NULL, NULL },
		{ "floating", NULL, NULL, NULL },
		{ "floating", "0", NULL, NULL },
		{ "floating", "1", NULL, NULL },
		{ "location", NULL, NULL, NULL },
		{ "location", "bottom", NULL, NULL },
		{ "location", "top", NULL, NULL },
	};
	struct {
		int want, argc;
		char *argv[6];
		const char *out, *err;
	} routes[] = {
		{ 2, 1, { "mkd", NULL }, NULL, "usage: mkd " },
		{ 2, 2, { "mkd", "-v", NULL }, NULL, "usage: mkd " },
		{ 2,
		  2,
		  { "mkd", "--bogus", NULL },
		  NULL,
		  "unknown option '--bogus'" },
		{ 2, 2, { "mkd", "-o", NULL }, NULL, "unknown option '-o'" },
		{ 0, 2, { "mkd", "-h", NULL }, "usage: mkd ", NULL },
		{ 0, 2, { "mkd", "-vh", NULL }, "usage: mkd ", NULL },
		{ 0, 2, { "mkd", "-th", NULL }, "usage: mkd [-v] -t ", NULL },
		{ 0,
		  2,
		  { "mkd", "-ph", NULL },
		  "usage: mkd [-v] -p [1 | 0 | -s]",
		  NULL },
		{ 0,
		  2,
		  { "mkd", "-tih", NULL },
		  "usage: mkd [-v] -t -i [1 | 0 | -s] [NAME...]",
		  NULL },
		{ 0,
		  3,
		  { "mkd", "-h", "-ti", NULL },
		  "usage: mkd [-v] -t -i [1 | 0 | -s] [NAME...]",
		  NULL },
		{ 0,
		  3,
		  { "mkd", "-h", "-v", NULL },
		  "usage: mkd -v CMD",
		  NULL },
	};
	char cli_dir[PATH_MAX], *out, *err, *text;
	struct vec a = { 0 };
	long maxrss = 0;
	int j, tv = -1;
	size_t i;
	pid_t (*prev_spawn)(char *const *, int, int, const char *);

	snprintf(cli_dir, sizeof(cli_dir), "%s/cli", tmp);
	mkdir_p(cli_dir);

	/* 4 real child checks: 2 mkd_wait maxrss + 2 mkd_capture checks. */
	for (j = 0; j < 2; j++) {
		pid_t pid = mkd_spawn((char *[]){ (char *)self_bin,
		                                  j ? "--usage-descendant" :
		                                      "--usage-fixture",
		                                  NULL },
		                      -1, -1, NULL);

		CHECK(mkd_wait(pid, &maxrss) == 23 &&
		      maxrss >= 3 * 1024 * 1024);
	}
	CHECK(mkd_capture((char *[]){ (char *)self_bin, "--fixture", NULL }, 1,
	                  0, &text) == 7);
	CHECK(strstr(text, "fixture output\n") &&
	      strstr(text, "fixture error\n"));
	free(text);
	CHECK(mkd_capture((char *[]){ (char *)self_bin, "--fixture", NULL }, 0,
	                  1, &text) == 7);
	CHECK(!strcmp(text, "fixture output\n"));
	free(text);

	/* Toggle parser, vec growth, and module labels. */
	CHECK(mkd_parse_toggle("0", &tv) == 1 && tv == 0);
	CHECK(mkd_parse_toggle("1", &tv) == 1 && tv == 1);
	CHECK(mkd_parse_toggle("0", NULL) == 1 &&
	      mkd_parse_toggle("1", NULL) == 1);
	for (i = 0; i < TEST_LEN(bad_toggles); i++)
		CHECK(!mkd_parse_toggle(bad_toggles[i], &tv));
	for (j = 0; j < 64; j++) {
		vpush_owned(&a, pathf("%d", j));
		CHECK(a.n == (size_t)j + 1 && vargv(&a)[a.n] == NULL);
	}
	CHECK(!strcmp(a.v[63], "63"));
	vfree(&a);
	for (i = 0; i < TEST_LEN(labels); i++) {
		const struct module *m = fm(labels[i].in);
		if (m)
			CHECK(!strcmp(m->tt, labels[i].want));
	}

	/* In-process help dispatch routing and unknown-option exit 2. */
	for (i = 0; i < TEST_LEN(routes); i++)
		check_cli(cli_dir, routes[i].want, routes[i].argc,
		          routes[i].argv, routes[i].out, routes[i].err);
	CHECK(run_cli_captured(cli_dir, 2, (char *[]){ "mkd", "-h", NULL },
	                       &out, &err) == 0 &&
	      !*err && !strcmp(out, u_top));
	CHECK(!strstr(out, "--folder") && !strstr(out, "BACKUP_DIR") &&
	      !strstr(out, "overview") && !strstr(out, "-o") &&
	      !strstr(out, "-V"));
	free(out);
	free(err);
	CHECK(run_cli_captured(cli_dir, 2, (char *[]){ "mkd", "-pmdh", NULL },
	                       &out, &err) == 0 &&
	      !*err);
	CHECK(strstr(out, "usage: mkd [-v] -p") &&
	      strstr(out, "usage: mkd [-v] -m") &&
	      strstr(out, "usage: mkd [-v] -d"));
	free(out);
	free(err);
	for (i = 0; i < TEST_LEN(help_cmds); i++) {
		char *a1[4] = { "mkd", (char *)help_cmds[i].cmd, "-h", NULL };
		char *a2[4] = { "mkd", "-h", (char *)help_cmds[i].cmd, NULL };

		check_cli(cli_dir, 0, 3, a1, help_cmds[i].needle, NULL);
		check_cli(cli_dir, 0, 3, a2, help_cmds[i].needle, NULL);
	}
	CHECK(run_cli_captured(cli_dir, 3,
	                       (char *[]){ "mkd", "-t", "-h", NULL }, &out,
	                       &err) == 0 &&
	      !*err);
	CHECK(strstr(out, "-i [1|0|-s]") && strstr(out, "-a COLOR") &&
	      strstr(out, "-d DECO") && strstr(out, "-l") &&
	      !strstr(out, "--icons") && !strstr(out, "--folder"));
	free(out);
	free(err);

	/* In-process -p forwarding via synthetic-PID spawn_proc (0 forks). */
	prev_spawn = spawn_proc;
	spawn_proc = hu_panel_items_spawn;
	for (i = 0; i < TEST_LEN(psets); i++) {
		const char *k = psets[i][0], *v1 = psets[i][1],
			   *v2 = psets[i][2], *v3 = psets[i][3];
		char *av[7] = { "mkd",      "-p",       (char *)k, (char *)v1,
		                (char *)v2, (char *)v3, NULL };
		char want[128];
		int ac = !v1 ? 3 : (!v2 ? 4 : 6);

		if (!v1)
			snprintf(want, sizeof(want), "ARG:get|%s\n", k);
		else if (!v2)
			snprintf(want, sizeof(want),
			         "ARG:set|%s|%s\nPASS: panel %s %s%s", k, v1,
			         k, v1, !strcmp(k, "size") ? " points" : "");
		else
			snprintf(want, sizeof(want),
			         "ARG:set|%s|%s|%s|%s\nPASS: panel %s %s %s "
			         "%s",
			         k, v1, v2, v3, k, v1, v2, v3);
		check_cli(cli_dir, 0, ac, av, want, NULL);
	}
	check_cli(cli_dir, 0, 8,
	          (char *[]){ "mkd", "-p", "size", "64", "blur", "0",
	                      "location", "bottom", NULL },
	          "ARG:set|size|64|blur|0|location|bottom\n"
	          "PASS: panel size 64 points, blur 0, location bottom",
	          NULL);
	check_cli(cli_dir, 0, 4,
	          (char *[]){ "mkd", "-p", "size", "blur", NULL },
	          "ARG:get|size\nARG:get|blur\n", NULL);
	check_cli(cli_dir, 0, 4, (char *[]){ "mkd", "-pn", "blur", "3", NULL },
	          "ARG:set|blur|3\nPASS: panel blur 3", NULL);
	spawn_proc = prev_spawn;

	/* Icon theme restore with no themed icons reports native unchanged. */
	check_cli(cli_dir, 0, 3, (char *[]){ "mkd", "-ti", "0", NULL },
	          "NATV: Icon theme is already native (unchanged).", NULL);
	check_cli(cli_dir, 0, 4, (char *[]){ "mkd", "-t", "-i", "0", NULL },
	          "NATV: Icon theme is already native (unchanged).", NULL);

	test_mkd_elevation(cli_dir);
}

int __attribute__((weak))
test_status_owners(void)
{
	return 0;
}

int __attribute__((weak))
test_runtime_ctl(void)
{
	return 0;
}

int __attribute__((weak))
test_windowserver_replace(void)
{
	return 0;
}

int
main(int argc, char **argv)
{
	char tmp[PATH_MAX];

	if (argc > 1 && !strcmp(argv[1], "--usage-fixture")) {
		volatile unsigned char *memory = malloc(4 * 1024 * 1024);
		int j;

		CHECK(memory);
		for (j = 0; j < 4 * 1024 * 1024; j += 4096)
			memory[j] = (unsigned char)j;
		return 23;
	}
	if (argc > 1 && !strcmp(argv[1], "--usage-descendant"))
		return wait_status(mkd_spawn(
			(char *[]){ argv[0], "--usage-fixture", NULL }, -1, -1,
			NULL));
	if (argc > 1 && !strcmp(argv[1], "--fixture")) {
		fputs("fixture output\n", stdout);
		fputs("fixture error\n", stderr);
		return 7;
	}

	argv0 = "host-unit-test";
	test_mkdtemp(tmp, sizeof(tmp), "mkd-host-unit");

	test_asset_path_suite(tmp);
	test_cache_publish_suite(tmp);
	test_diag_suite(tmp);
	test_icon_bitmap_suite();
	test_mkd_install_suite(tmp);
	test_report_suite(tmp);
	test_theme_pure_suite(tmp);
	test_icon_theme_suite(tmp);
	test_config_json_suite(tmp);
	test_bundle_mk4b_suite(tmp);
	test_mkd_cli_parse_suite();
	test_mkd_cli_dispatch_suite(tmp, argv[0]);

	test_rmtree(tmp);
	CHECK(test_status_owners() == 0);
	CHECK(test_runtime_ctl() == 0);
	CHECK(test_windowserver_replace() == 0);
	puts("PASS: host-unit consolidated suite (asset-path, cache-publish, "
	     "diag, icon-bitmap, install, report, theme, icon-theme, config, "
	     "bundle, mkd-cli, status-owners, runtime-ctl, windowserver)");
	return 0;
}
