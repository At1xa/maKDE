#define _DARWIN_C_SOURCE
#include <CommonCrypto/CommonDigest.h>
#include <ctype.h>
#include <stdint.h>
#include <sys/xattr.h>

#include "helpers.h"
#include "../src/digest.h"
#include "../src/icon-cache.h"
#include "../src/util.h"
#include "../src/theme.h"

char *argv0 = "theme-test";
static const char *test_root;

int
elevate_once(void)
{
	char bn[PATH_MAX];

	snprintf(bn, sizeof(bn), "%s/build/mkd-root", test_root);
	return mkd_run((char *[]){ bn, "run", "test-sock", NULL },
	                MKD_FD_NULL, MKD_FD_NULL);
}

int
elevate_run(char *const av[], int quiet_stdout)
{
	struct vec a = { 0 };
	char bn[PATH_MAX];
	int i, rc;

	if (!geteuid())
		return mkd_run(av,
		                quiet_stdout ? MKD_FD_NULL : MKD_FD_INHERIT,
		                MKD_FD_INHERIT);
	if (elevate_once())
		return 1;
	snprintf(bn, sizeof(bn), "%s/build/mkd-root", test_root);
	mkd_vpushm(&a, bn, "run", "test-sock", (char *)0);
	for (i = 0; av[i]; i++)
		vpush(&a, av[i]);
	rc = mkd_run(vargv(&a), quiet_stdout ? MKD_FD_NULL : MKD_FD_INHERIT,
	              MKD_FD_INHERIT);
	return vfree(&a), rc;
}

static void
slug_for(const char *s, char *out, size_t cap)
{
	size_t i = 0;

	for (; *s && i + 1 < cap; s++)
		out[i++] = isalnum((unsigned char)*s) || *s == '.' ||
		                           *s == '_' || *s == '-' ?
		                   *s :
		                   '_';
	out[i] = '\0';
}

static void
hex64(const char *s, char out[65])
{
	static const char hx[] = "0123456789abcdef";
	unsigned h = 2166136261u;
	size_t i;

	for (; s && *s; s++)
		h = (h ^ (unsigned char)*s) * 16777619u;
	for (i = 0; i < 64; i++) {
		h = h * 1664525u + 1013904223u;
		out[i] = hx[(h >> 24) & 15];
	}
	out[64] = '\0';
}

static void
uuid_for(const char *s, char out[44])
{
	static const char hx[] = "0123456789ABCDEF";
	unsigned h = 2166136261u;
	size_t i;

	for (; *s; s++)
		h = (h ^ (unsigned char)*s) * 16777619u;
	for (i = 0; i < 36; i++) {
		if (i == 8 || i == 13 || i == 18 || i == 23) {
			out[i] = '-';
		} else {
			h = h * 1664525u + 1013904223u;
			out[i] = hx[(h >> 24) & 15];
		}
	}
	memcpy(out + 36, ".isdata", 8);
}

static int
fixture(int argc, char **argv)
{
	const char *name = strrchr(argv[0], '/');
	const char *trace = getenv("MKD_THEME_TRACE");
	const char *fstate = getenv("MKD_THEME_FSTATE");
	const char *last_stage = getenv("MKD_THEME_LAST_STAGE");
	FILE *file = fopen(trace, "a");
	char slug[PATH_MAX], *path, *body;
	int i;

	name = name ? name + 1 : argv[0];
	CHECK(file && fstate);
	fprintf(file, "%s", name);
	for (i = 1; i < argc; i++)
		fprintf(file, "\t%s", argv[i]);
	fputc('\n', file);
	CHECK(fclose(file) == 0);

	if (!strcmp(name, "mkd-root")) {
		if (argc == 3)
			return 0;
		CHECK(argc > 3);
		execv(argv[3], argv + 3);
		return 127;
	}
	if (!strcmp(name, "sysctl")) {
		puts("2");
		return 0;
	}
	if (!strcmp(argv[1], "reset-themed")) {
		CHECK(argc == 2);
		mkd_remove_tree(fstate, 0);
		mkdir_p(fstate);
		puts("Removed 2 cache bitmaps.");
		return 0;
	}
	CHECK(argc >= 3);
	if (!strcmp(argv[1], "status")) {
		for (i = 2; i < argc; i++) {
			char *partial, *applied;

			slug_for(argv[i], slug, sizeof(slug));
			partial = pathf("%s/%s.partial", fstate, slug);
			applied = pathf("%s/%s.applied", fstate, slug);
			printf("%s\t%s\n",
			       mkd_file_exists(partial) ? "partial" :
			       mkd_file_exists(applied) ? "applied" :
			                                  "none",
			       argv[i]);
			free(partial);
			free(applied);
		}
		return 0;
	}
	if (!strcmp(argv[1], "prepare") || !strcmp(argv[1], "prepare-batch")) {
		int is_app = !strcmp(name, "appicon-core");
		int batch = !strcmp(argv[1], "prepare-batch");
		int count = batch ? (argc - 2) / 4 : 1;
		int k;

		if (batch)
			CHECK(argc >= 6 && ((argc - 2) % 4) == 0);
		else
			CHECK(argc == 6 &&
			      !strcmp(argv[is_app ? 5 : 4], "match"));
		for (k = 0; k < count; k++) {
			const char *target = batch  ? argv[2 + k * 4] :
			                     is_app ? argv[2] :
			                              argv[5];
			const char *image = batch  ? argv[2 + k * 4 + 1] :
			                    is_app ? argv[3] :
			                             argv[2];
			const char *dir = batch  ? argv[2 + k * 4 + 2] :
			                  is_app ? argv[4] :
			                           argv[3];
			const char *mode = batch  ? argv[2 + k * 4 + 3] :
			                   is_app ? argv[5] :
			                            argv[4];
			const char *base = strrchr(image, '/');
			char parent[PATH_MAX], bef[65], aft[65], uaft[65],
				uid[44];

			CHECK(!strcmp(mode, "match"));
			if (batch && strstr(target, "fail-me")) {
				printf("FAIL\t%d\n", k);
				fflush(stdout);
				continue;
			}
			if (last_stage && *last_stage) {
				snprintf(parent, sizeof(parent), "%s", dir);
				if (mkd_parent_dir(parent))
					test_write_text(last_stage, parent);
			}
			body = is_app ? pathf("app:%s", target) :
			                copy_string(target);
			test_write_textf(dir, "target.txt", body);
			free(body);
			hex64("before", bef);
			hex64(base && base[1] ? base + 1 : image, aft);
			hex64(target, uaft);
			uuid_for(target, uid);
			body = pathf("00000000-0000-0000-0000-000000000000."
			             "isdata\t%s\t%s\n%s\t%s\t%s\n",
			             bef, aft, uid, bef, uaft);
			test_write_textf(dir, "manifest.tsv", body);
			free(body);
			if (batch) {
				printf("OK\t%d\n", k);
				fflush(stdout);
			}
		}
		return 0;
	}
	if (!strcmp(argv[1], "forget")) {
		char *text, *save = NULL, *line;
		struct vec lines = { 0 };
		size_t j;

		CHECK(argc >= 4);
		path = pathf("%s/manifest.tsv", argv[2]);
		text = read_text(path);
		CHECK(text);
		for (line = strtok_r(text, "\n", &save); line;
		     line = strtok_r(NULL, "\n", &save)) {
			for (i = 3; i < argc; i++)
				if (!strncmp(line, argv[i], strlen(argv[i])) &&
				    line[strlen(argv[i])] == '\t')
					break;
			if (i == argc)
				vpush(&lines, line);
		}
		file = fopen(path, "w");
		CHECK(file);
		for (j = 0; j < lines.n; j++)
			fprintf(file, "%s\n", lines.v[j]);
		CHECK(fclose(file) == 0);
		vfree(&lines);
		free(text);
		free(path);
		return 0;
	}
	if (!strcmp(argv[1], "apply")) {
		for (i = 2; i < argc; i++) {
			char *tpath = pathf("%s/target.txt", argv[i]);
			char *tg = read_text(tpath), *p2;

			CHECK(tg && *tg);
			mkd_chomp(tg);
			slug_for(tg, slug, sizeof(slug));
			p2 = pathf("%s/%s.partial", fstate, slug);
			unlink(p2);
			free(p2);
			p2 = pathf("%s/%s.applied", fstate, slug);
			test_write_text(p2, "1\n");
			free(p2);
			free(tg);
			free(tpath);
		}
		return 0;
	}
	if (!strcmp(argv[1], "reset-list")) {
		for (i = 2; i < argc; i++) {
			char *ap, *pt, uid[44];

			slug_for(argv[i], slug, sizeof(slug));
			ap = pathf("%s/%s.applied", fstate, slug);
			pt = pathf("%s/%s.partial", fstate, slug);
			if (mkd_file_exists(ap) || mkd_file_exists(pt)) {
				uuid_for(argv[i], uid);
				path = pathf("%s/map-%s", fstate, uid);
				test_write_text(path, slug);
				free(path);
				printf("%s\n", uid);
			}
			free(ap);
			free(pt);
		}
		return 0;
	}
	if (!strcmp(argv[1], "reset-delete")) {
		for (i = 2; i < argc; i++) {
			char *mp = pathf("%s/map-%s", fstate, argv[i]);
			char *sl = read_text(mp), *p2;

			if (sl) {
				mkd_chomp(sl);
				p2 = pathf("%s/%s.applied", fstate, sl);
				unlink(p2);
				free(p2);
				p2 = pathf("%s/%s.partial", fstate, sl);
				unlink(p2);
				free(p2);
				free(sl);
				unlink(mp);
			}
			free(mp);
		}
		puts("Deleted 1 cache bitmaps.");
		return 0;
	}
	CHECK(!strcmp(argv[1], "check-size"));
	path = pathf("%s/manifest.tsv", argv[2]);
	CHECK(mkd_file_exists(path));
	free(path);
	return 0;
}

static void
check_stage_cleaned(const char *last_stage, const char *tmp,
                    const char *data_dir)
{
	char *stage = read_text(last_stage), *b1, *b2;

	CHECK(stage && *stage);
	mkd_chomp(stage);
	CHECK(!test_exists(stage));
	free(stage);
	b1 = pathf("%s/backups", data_dir);
	b2 = pathf("%s/backups", tmp);
	CHECK(!test_exists(b1) && !test_exists(b2));
	free(b1);
	free(b2);
}

static void
test_theme_active(const char *tmp)
{
	char *store = pathf("%s/icon-store", tmp);
	char *missing = pathf("%s/no-such-store", tmp);
	char *outside = pathf("%s/outside.isdata", tmp);
	char *bad_nm, *good_nm, *link_nm, *dir_nm;
	char tag64[65], tag65[66];

	hex64("theme-active-tag", tag64);
	memcpy(tag65, tag64, 64);
	tag65[64] = '0';
	tag65[65] = '\0';

	mkdir_p(store);
	CHECK(setenv("MKD_ICON_STORE", missing, 1) == 0);
	CHECK(theme_active() == 0);

	CHECK(setenv("MKD_ICON_STORE", store, 1) == 0);
	CHECK(theme_active() == 0);

	/* Invalid filename with valid 64-byte xattr must not count. */
	bad_nm = pathf("%s/not-a-uuid.isdata", store);
	test_write_text(bad_nm, "bytes");
	CHECK(setxattr(bad_nm, "org.makde.icon-theme", tag64, 64, 0,
	               XATTR_NOFOLLOW) == 0);
	CHECK(theme_active() == 0);

	/* Symlink with valid UUID pointing to tagged file must not count. */
	test_write_text(outside, "bytes");
	CHECK(setxattr(outside, "org.makde.icon-theme", tag64, 64, 0,
	               XATTR_NOFOLLOW) == 0);
	link_nm =
		pathf("%s/11111111-2222-3333-4444-555555555555.isdata", store);
	CHECK(symlink(outside, link_nm) == 0);
	CHECK(theme_active() == 0);

	/* Directory with valid UUID and 64-byte xattr must not count. */
	dir_nm =
		pathf("%s/AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE.isdata", store);
	mkdir_p(dir_nm);
	CHECK(setxattr(dir_nm, "org.makde.icon-theme", tag64, 64, 0,
	               XATTR_NOFOLLOW) == 0);
	CHECK(theme_active() == 0);

	/* Valid UUID regular file: missing, short, and too-long xattrs fail;
	 * exact 64-byte xattr activates; removexattr deactivates. */
	good_nm =
		pathf("%s/01234567-89AB-CDEF-0123-456789ABCDEF.isdata", store);
	test_write_text(good_nm, "icon");
	CHECK(theme_active() == 0);
	CHECK(setxattr(good_nm, "org.makde.icon-theme", tag64, 16, 0,
	               XATTR_NOFOLLOW) == 0);
	CHECK(theme_active() == 0);
	CHECK(setxattr(good_nm, "org.makde.icon-theme", tag65, 65, 0,
	               XATTR_NOFOLLOW) == 0);
	CHECK(theme_active() == 0);
	CHECK(setxattr(good_nm, "org.makde.icon-theme", tag64, 64, 0,
	               XATTR_NOFOLLOW) == 0);
	CHECK(theme_active() == 1);
	CHECK(removexattr(good_nm, "org.makde.icon-theme", XATTR_NOFOLLOW) ==
	      0);
	CHECK(theme_active() == 0);

	unsetenv("MKD_ICON_STORE");
	free(bad_nm);
	free(good_nm);
	free(link_nm);
	free(dir_nm);
	free(outside);
	free(missing);
	free(store);
}

static void
test_icon_table_resolution(const char *tmp)
{
	char *res, *path, *sdir = pathf("%s/search", tmp);
	const char *sdirs[1];

	sdirs[0] = sdir;
	CHECK(setenv("THEME", "/custom/theme.tsv", 1) == 0);
	res = mkd_resolve_icon_table(tmp, "breeze", sdirs, 1);
	CHECK(res && !strcmp(res, "/custom/theme.tsv"));
	free(res);
	unsetenv("THEME");

	/* Default fallback is config/icons.tsv. */
	res = mkd_resolve_icon_table(tmp, NULL, sdirs, 1);
	path = pathf("%s/config/icons.tsv", tmp);
	CHECK(res && !strcmp(res, path));
	free(res);
	res = mkd_resolve_icon_table(tmp, "missing", sdirs, 1);
	CHECK(res && !strcmp(res, path));
	free(res);
	free(path);

	/* Precedence: root/config > root/themes > search/config >
	 * search/themes. */
	test_write_textf(sdir, "themes/breeze.tsv", "place\tfolder\tred\n");
	res = mkd_resolve_icon_table(tmp, "breeze", sdirs, 1);
	path = pathf("%s/themes/breeze.tsv", sdir);
	CHECK(res && !strcmp(res, path));
	free(res);
	free(path);

	test_write_textf(sdir, "config/breeze.tsv", "place\tfolder\tred\n");
	res = mkd_resolve_icon_table(tmp, "breeze", sdirs, 1);
	path = pathf("%s/config/breeze.tsv", sdir);
	CHECK(res && !strcmp(res, path));
	free(res);
	free(path);

	test_write_textf(tmp, "themes/breeze.tsv", "place\tfolder\tred\n");
	res = mkd_resolve_icon_table(tmp, "breeze", sdirs, 1);
	path = pathf("%s/themes/breeze.tsv", tmp);
	CHECK(res && !strcmp(res, path));
	free(res);
	free(path);

	test_write_textf(tmp, "config/breeze.tsv", "place\tfolder\tred\n");
	res = mkd_resolve_icon_table(tmp, "breeze", sdirs, 1);
	path = pathf("%s/config/breeze.tsv", tmp);
	CHECK(res && !strcmp(res, path));
	free(res);
	free(path);
	free(sdir);
}

static void
test_kde_setting_resolution(const char *tmp)
{
	char home[PATH_MAX], xdg[PATH_MAX], data[PATH_MAX], path[PATH_MAX],
		out[256];

	snprintf(home, sizeof(home), "%s/rs-home", tmp);
	snprintf(xdg, sizeof(xdg), "%s/rs-xdg", tmp);
	snprintf(data, sizeof(data), "%s/rs-data", tmp);
	unsetenv("MKD_THEME");
	unsetenv("MKD_ICON_THEME");
	unsetenv("MKD_COLOR_SCHEME");
	unsetenv("MKD_LOOK_AND_FEEL");
	unsetenv("MKD_CONFIG_DIR");
	unsetenv("XDG_CONFIG_HOME");
	CHECK(setenv("HOME", home, 1) == 0);
	CHECK(setenv("XDG_DATA_HOME", xdg, 1) == 0);
	CHECK(setenv("MKD_DATA_DIR", data, 1) == 0);

	test_write_textf(home, ".config/makde/config.json",
	                 "{\"theme\": \"test\"}\n");
	test_write_textf(home, ".config/makde/themes/test.json",
	                 "{\"lookAndFeel\":\"org.test.lnf\","
	                 "\"plasmaTheme\":\"test-plasma\","
	                 "\"colorScheme\":\"TestScheme\","
	                 "\"iconTheme\":\"test-icons\"}\n");
	CHECK(mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme", "name",
	                              "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "test-plasma"));
	CHECK(mkd_kde_resolve_setting("MKD_ICON_THEME", "kdeglobals][Icons",
	                              "Theme", "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "test-icons"));
	CHECK(mkd_kde_resolve_setting("MKD_COLOR_SCHEME",
	                              "kdeglobals][General", "ColorScheme",
	                              "Oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "TestScheme"));

	test_write_textf(xdg,
	                 "plasma/look-and-feel/org.test.lnf/contents/defaults",
	                 "[plasmarc][Theme]\nname=lnf-plasma\n"
	                 "[kdeglobals][Icons]\nTheme=lnf-icons\n");
	test_write_textf(home, ".config/makde/themes/test.json",
	                 "{\"lookAndFeel\":\"org.test.lnf\"}\n");
	CHECK(mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme", "name",
	                              "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "lnf-plasma"));
	CHECK(mkd_kde_resolve_setting("MKD_ICON_THEME", "kdeglobals][Icons",
	                              "Theme", "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "lnf-icons"));

	test_write_textf(
		data, "kde/plasma/look-and-feel/org.kde.override/contents/defaults",
		"[plasmarc][Theme]\nname=override-plasma\n");
	CHECK(setenv("MKD_LOOK_AND_FEEL", "org.kde.override", 1) == 0);
	CHECK(mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme", "name",
	                              "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "override-plasma"));

	CHECK(setenv("MKD_THEME", "env-plasma", 1) == 0);
	CHECK(mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme", "name",
	                              "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "env-plasma"));

	unsetenv("MKD_THEME");
	unsetenv("MKD_LOOK_AND_FEEL");
	snprintf(path, sizeof(path), "%s/.config/makde", home);
	mkd_remove_tree(path, 0);
	CHECK(mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme", "name",
	                              "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "oxygen"));
}

static void
make_isdata(unsigned char out[40], unsigned char fill)
{
	uint32_t u[3] = { 5u, 4u, 1u };
	float f[6] = { 1.f, 1.f, 1.f, 1.f, 1.f, 1.f };

	memcpy(out, u, 12);
	memcpy(out + 12, f, 24);
	memset(out + 36, fill, 4);
}

static void
write_bytes(const char *path, const void *buf, size_t len)
{
	char parent[PATH_MAX];
	int fd;

	snprintf(parent, sizeof(parent), "%s", path);
	if (mkd_parent_dir(parent))
		mkdir_p(parent);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	CHECK(fd >= 0);
	CHECK(mkd_write_all(fd, buf, len) == 0);
	CHECK(close(fd) == 0);
}

static int
file_eq_bytes(const char *path, const void *want, size_t len)
{
	unsigned char buf[128];
	struct stat sb;
	int fd;
	ssize_t n;

	if (len > sizeof(buf) || lstat(path, &sb) || !S_ISREG(sb.st_mode) ||
	    (size_t)sb.st_size != len)
		return 0;
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return 0;
	n = read(fd, buf, len);
	close(fd);
	return n == (ssize_t)len && memcmp(buf, want, len) == 0;
}

static void
test_icon_cache_real(const char *tmp, const char *binary)
{
	static const char u_stock[] =
		"AAAAAAAA-1111-2222-3333-444444444444.isdata";
	static const char u_tagged[] =
		"BBBBBBBB-1111-2222-3333-444444444444.isdata";
	static const char u_badtag[] =
		"CCCCCCCC-1111-2222-3333-444444444444.isdata";
	static const char u_nonhex[] =
		"EEEEEEEE-1111-2222-3333-444444444444.isdata";
	static const char u_apply[] =
		"DDDDDDDD-1111-2222-3333-444444444444.isdata";
	static const char junk[] = "not-a-valid-isdata-bitmap";
	char bdir[PATH_MAX], tag64[65], nonhex[64];
	char orig_sha[65], new_sha[65], junk_sha[65];
	unsigned char orig_bm[40], new_bm[40], wrong_bm[40];
	char *core, *store, *p_stock, *p_tagged, *p_badtag, *p_nonhex,
		*p_apply;
	char *st_sha, *st_hdr, *st_miss, *st_ok, *rp, *mf;
	DIR *dp;
	struct dirent *de;

	snprintf(bdir, sizeof(bdir), "%s", binary);
	CHECK(mkd_parent_dir(bdir));
	core = pathf("%s/foldericon-core", bdir);
	CHECK(mkd_file_exists(core));

	store = pathf("%s/real-icon-store", tmp);
	mkdir_p(store);
	CHECK(setenv("MKD_ICON_STORE", store, 1) == 0);

	hex64("real-tagged", tag64);
	memset(nonhex, 'z', sizeof(nonhex));
	p_stock = pathf("%s/%s", store, u_stock);
	p_tagged = pathf("%s/%s", store, u_tagged);
	p_badtag = pathf("%s/%s", store, u_badtag);
	p_nonhex = pathf("%s/%s", store, u_nonhex);
	p_apply = pathf("%s/%s", store, u_apply);

	/* reset-delete removes only validly 64-byte-hex-tagged entries and
	 * preserves untagged or malformed-xattr stock entries. */
	test_write_text(p_stock, "stock-orig");
	test_write_text(p_tagged, "themed-entry");
	CHECK(setxattr(p_tagged, MKD_ICON_XATTR, tag64, 64, 0,
	               XATTR_NOFOLLOW) == 0);
	test_write_text(p_badtag, "short-xattr");
	CHECK(setxattr(p_badtag, MKD_ICON_XATTR, tag64, 16, 0,
	               XATTR_NOFOLLOW) == 0);
	test_write_text(p_nonhex, "nonhex-xattr");
	CHECK(setxattr(p_nonhex, MKD_ICON_XATTR, nonhex, 64, 0,
	               XATTR_NOFOLLOW) == 0);

	CHECK(mkd_run((char *[]){ core, "reset-delete", (char *)u_stock,
	                           (char *)u_tagged, (char *)u_badtag,
	                           (char *)u_nonhex, NULL },
	               MKD_FD_NULL, MKD_FD_NULL) == 0);
	CHECK(!mkd_file_exists(p_tagged));
	CHECK(file_eq_bytes(p_stock, "stock-orig", 10));
	CHECK(file_eq_bytes(p_badtag, "short-xattr", 11));
	CHECK(file_eq_bytes(p_nonhex, "nonhex-xattr", 12));
	CHECK(mkd_run((char *[]){ core, "reset-delete", "../escape.isdata",
	                           NULL },
	               MKD_FD_NULL, MKD_FD_NULL) != 0);

	/* Atomic apply: invalid/missing staged replacements fail BEFORE
	 * replacing STORE/<nm>, leaving the existing entry intact. */
	make_isdata(orig_bm, 0x11);
	make_isdata(new_bm, 0x22);
	make_isdata(wrong_bm, 0x33);
	mkd_sha256_bytes(orig_bm, sizeof(orig_bm), orig_sha);
	mkd_sha256_bytes(new_bm, sizeof(new_bm), new_sha);
	mkd_sha256_bytes(junk, sizeof(junk) - 1, junk_sha);
	write_bytes(p_apply, orig_bm, sizeof(orig_bm));

	/* 1. SHA mismatch */
	st_sha = pathf("%s/stage-bad-sha", tmp);
	rp = pathf("%s/replacement/%s", st_sha, u_apply);
	write_bytes(rp, wrong_bm, sizeof(wrong_bm));
	free(rp);
	mf = pathf("%s\t%s\t%s\n", u_apply, orig_sha, new_sha);
	test_write_textf(st_sha, "manifest.tsv", mf);
	free(mf);
	CHECK(mkd_run((char *[]){ core, "apply", st_sha, NULL }, MKD_FD_NULL,
	               MKD_FD_NULL) != 0);
	CHECK(file_eq_bytes(p_apply, orig_bm, sizeof(orig_bm)));

	/* 2. Bad icon bitmap header even with matching SHA */
	st_hdr = pathf("%s/stage-bad-hdr", tmp);
	rp = pathf("%s/replacement/%s", st_hdr, u_apply);
	write_bytes(rp, junk, sizeof(junk) - 1);
	free(rp);
	mf = pathf("%s\t%s\t%s\n", u_apply, orig_sha, junk_sha);
	test_write_textf(st_hdr, "manifest.tsv", mf);
	free(mf);
	CHECK(mkd_run((char *[]){ core, "apply", st_hdr, NULL }, MKD_FD_NULL,
	               MKD_FD_NULL) != 0);
	CHECK(file_eq_bytes(p_apply, orig_bm, sizeof(orig_bm)));

	/* 3. Missing replacement file */
	st_miss = pathf("%s/stage-missing", tmp);
	mf = pathf("%s\t%s\t%s\n", u_apply, orig_sha, new_sha);
	test_write_textf(st_miss, "manifest.tsv", mf);
	free(mf);
	CHECK(mkd_run((char *[]){ core, "apply", st_miss, NULL },
	               MKD_FD_NULL, MKD_FD_NULL) != 0);
	CHECK(file_eq_bytes(p_apply, orig_bm, sizeof(orig_bm)));

	/* 4. Valid staged replacement atomically replaces and tags entry */
	st_ok = pathf("%s/stage-ok", tmp);
	rp = pathf("%s/replacement/%s", st_ok, u_apply);
	write_bytes(rp, new_bm, sizeof(new_bm));
	free(rp);
	mf = pathf("%s\t%s\t%s\n", u_apply, orig_sha, new_sha);
	test_write_textf(st_ok, "manifest.tsv", mf);
	free(mf);
	CHECK(mkd_run((char *[]){ core, "apply", st_ok, NULL }, MKD_FD_NULL,
	               MKD_FD_NULL) == 0);
	CHECK(file_eq_bytes(p_apply, new_bm, sizeof(new_bm)));
	CHECK(mkd_icon_has_xattr(p_apply, new_sha) == 1);

	/* Ensure no temp staging files remain in store. */
	dp = opendir(store);
	CHECK(dp != NULL);
	while ((de = readdir(dp)))
		CHECK(strncmp(de->d_name, ".mkd-", sizeof(".mkd-") - 1) != 0);
	closedir(dp);

	/* reset-themed removes the newly tagged entry and preserves stock. */
	CHECK(mkd_run((char *[]){ core, "reset-themed", NULL }, MKD_FD_NULL,
	               MKD_FD_NULL) == 0);
	CHECK(!mkd_file_exists(p_apply));
	CHECK(file_eq_bytes(p_stock, "stock-orig", 10));

	unsetenv("MKD_ICON_STORE");
	free(core);
	free(store);
	free(p_stock);
	free(p_tagged);
	free(p_badtag);
	free(p_nonhex);
	free(p_apply);
	free(st_sha);
	free(st_hdr);
	free(st_miss);
	free(st_ok);
}

int
main(int argc, char **argv)
{
	char tmp[PATH_MAX], binary[PATH_MAX], slug[PATH_MAX];
	char *table, *fstate, *last_stage, *data_dir, *trace, *app, *body;
	char *path, *home, *xdg_cfg;
	const char *tools[] = { "build/foldericon-core", "build/appicon-core",
	                        "build/mkd-root", "bin/sysctl" };

	if (getenv("MKD_THEME_TRACE") &&
	    strcmp(argv[0], getenv("MKD_THEME_BINARY")))
		return fixture(argc, argv);
	argv0 = "theme-test";
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc >= 4 && !strcmp(argv[1], "--run")) {
		test_root = argv[2];
		return theme_run(test_root, argv[3], argc - 4, argv + 4);
	}
	CHECK(realpath(argv[0], binary));
	test_mkdtemp(tmp, sizeof(tmp), "mkd-theme");
	test_root = tmp;
	data_dir = pathf("%s/data", tmp);
	home = pathf("%s/home", tmp);
	xdg_cfg = pathf("%s/xdg-cfg", tmp);
	table = pathf("%s/config/icons.tsv", tmp);
	fstate = pathf("%s/fake-state", tmp);
	last_stage = pathf("%s/last-stage", tmp);
	trace = pathf("%s/trace", tmp);
	app = pathf("%s/Example App.app", tmp);
	mkdir_p(app);
	mkdir_p(fstate);
	mkdir_p(home);

	body = pathf("# fixture\nplace\tfolder\tplaces/red\n"
	             "place\ttype:test\tplaces/blue\n"
	             "app\t%s\tplaces/blue\n"
	             "app\t/nonexistent/app\tplaces/red\n",
	             app);
	test_write_text(table, body);
	free(body);
	test_write_textf(tmp, "assets/icons/places/red/16.png", "red");
	test_write_textf(tmp, "build/assets/icons/places/blue/16.png", "blue");
	test_symlink_tools(binary, tmp, tools, TEST_LEN(tools));
	path = pathf("%s/bin:/usr/bin:/bin:/usr/sbin:/sbin", tmp);
	unsetenv("XDG_DATA_HOME");
	unsetenv("XDG_CONFIG_HOME");
	unsetenv("MKD_CONFIG_DIR");
	unsetenv("MKD_THEME");
	unsetenv("MKD_ICON_THEME");
	unsetenv("THEME");
	CHECK(!setenv("MKD_THEME_TRACE", trace, 1) &&
	      !setenv("MKD_THEME_FSTATE", fstate, 1) &&
	      !setenv("MKD_THEME_LAST_STAGE", last_stage, 1) &&
	      !setenv("MKD_THEME_BINARY", binary, 1) &&
	      !setenv("MKD_ROOT", tmp, 1) &&
	      !setenv("MKD_DATA_DIR", data_dir, 1) &&
	      !setenv("HOME", home, 1) && !setenv("PATH", path, 1));
	free(path);

	/* DRY_RUN=1: prepares, deduplicates shared bitmaps via forget,
	 * runs check-size, skips apply/mkd-root, cleans up stage dir. */
	CHECK(setenv("DRY_RUN", "1", 1) == 0);
	CHECK(theme_run(test_root, "apply", 0, NULL) == 0);
	TEST_EXPECT_TRACE(trace, "\tprepare\t");
	TEST_EXPECT_TRACE(trace, "\tforget\t");
	TEST_EXPECT_TRACE(trace, "\tcheck-size\t");
	TEST_REJECT_TRACE(trace, "\tapply\t");
	TEST_REJECT_TRACE(trace, "mkd-root");
	check_stage_cleaned(last_stage, tmp, data_dir);
	unsetenv("DRY_RUN");

	/* Real backup-free apply: prepares, deduplicates via forget, applies
	 * via mkd-root, cleans up stage dir, leaves zero backups/. */
	test_write_text(trace, "");
	CHECK(theme_run(test_root, "apply", 0, NULL) == 0);
	TEST_EXPECT_TRACE(trace, "\tprepare\t");
	TEST_EXPECT_TRACE(trace, "\tforget\t");
	TEST_EXPECT_TRACE(trace, "mkd-root\t");
	TEST_EXPECT_TRACE(trace, "\tapply\t");
	TEST_REJECT_TRACE(trace, "\texpand\t");
	TEST_REJECT_TRACE(trace, "\tupdate-cached\t");
	check_stage_cleaned(last_stage, tmp, data_dir);

	/* verify, status, and list query live status without mkd-root. */
	test_write_text(trace, "");
	CHECK(theme_run(test_root, "verify", 0, NULL) == 0);
	TEST_EXPECT_TRACE(trace, "\tstatus\t");
	TEST_REJECT_TRACE(trace, "\tverify-size\t");
	TEST_REJECT_TRACE(trace, "mkd-root");
	test_write_text(trace, "");
	CHECK(theme_run(test_root, "status", 0, NULL) == 0);
	TEST_EXPECT_TRACE(trace, "\tstatus\t");
	TEST_REJECT_TRACE(trace, "mkd-root");
	CHECK(theme_run(test_root, "list", 1, (char *[]){ "type:test" }) == 0);

	/* Filtered restore uses reset-list + reset-delete via mkd-root. */
	test_write_text(trace, "");
	CHECK(theme_run(test_root, "restore", 1, (char *[]){ "type:test" }) ==
	      0);
	TEST_EXPECT_TRACE(trace, "foldericon-core\treset-list\ttype:test");
	TEST_EXPECT_TRACE(trace, "mkd-root\t");
	TEST_EXPECT_TRACE(trace, "foldericon-core\treset-delete\t");
	TEST_REJECT_TRACE(trace, "reset-themed");
	CHECK(theme_run(test_root, "status", 1, (char *[]){ "type:test" }) !=
	      0);
	CHECK(theme_run(test_root, "verify", 1, (char *[]){ "type:test" }) !=
	      0);
	CHECK(theme_run(test_root, "status", 1, (char *[]){ "folder" }) == 0);
	CHECK(theme_run(test_root, "apply", 1, (char *[]){ "type:test" }) ==
	      0);
	check_stage_cleaned(last_stage, tmp, data_dir);
	CHECK(theme_run(test_root, "status", 0, NULL) == 0);

	/* Partial cache state fails status and verify until re-applied. */
	slug_for("type:test", slug, sizeof(slug));
	path = pathf("%s/%s.partial", fstate, slug);
	test_write_text(path, "1\n");
	free(path);
	CHECK(theme_run(test_root, "status", 0, NULL) != 0);
	CHECK(theme_run(test_root, "verify", 0, NULL) != 0);
	CHECK(theme_run(test_root, "apply", 0, NULL) == 0);
	check_stage_cleaned(last_stage, tmp, data_dir);
	CHECK(theme_run(test_root, "status", 0, NULL) == 0);

	/* Full restore (no filters) calls reset-themed via mkd-root. */
	test_write_text(trace, "");
	CHECK(theme_run(test_root, "restore", 0, NULL) == 0);
	TEST_EXPECT_TRACE(trace, "mkd-root\t");
	TEST_EXPECT_TRACE(trace, "foldericon-core\treset-themed");
	TEST_REJECT_TRACE(trace, "reset-list");
	TEST_REJECT_TRACE(trace, "reset-delete");
	CHECK(theme_run(test_root, "status", 0, NULL) != 0);
	CHECK(theme_run(test_root, "verify", 0, NULL) != 0);

	/* theme_active() real xattr checks against MKD_ICON_STORE. */
	test_theme_active(tmp);

	/* Real foldericon-core reset-delete and atomic apply guarantees. */
	test_icon_cache_real(tmp, binary);

	/* mkd_resolve_icon_table() config/icons.tsv + per-theme lookup. */
	test_icon_table_resolution(tmp);

	/* Dynamic place host auto + ~/.config/makde/config.json user overlay.
	 */
	{
		char *host_tbl = pathf("%s/host.tsv", tmp);
		char *lap =
			pathf("%s/assets/icons/devices/computer-laptop", tmp);
		char *desk = pathf("%s/assets/icons/devices/computer", tmp);
		char *cfg_json = pathf("{\"icons\":{\"places\":{\"/\":"
		                       "\"places/red\"},\"apps\":{\"%s\":"
		                       "\"places/blue\"}}}\n",
		                       app);
		char *tr;

		mkdir_p(lap);
		mkdir_p(desk);
		test_write_text(host_tbl, "place\thost\tauto\tthis-Mac\n");
		test_write_textf(home, ".config/makde/config.json", cfg_json);
		free(cfg_json);
		CHECK(setenv("THEME", host_tbl, 1) == 0);
		test_write_text(trace, "");
		CHECK(theme_run(test_root, "apply", 0, NULL) == 0);
		check_stage_cleaned(last_stage, tmp, data_dir);
		tr = read_text(trace);
		CHECK(tr && strstr(tr, "foldericon-core\tprepare\t") &&
		      strstr(tr, "\ttype:com.apple.") &&
		      (strstr(tr, "devices/computer-laptop") ||
		       strstr(tr, "devices/computer")) &&
		      strstr(tr, "\t/\n") &&
		      strstr(tr, "appicon-core\tprepare\t") &&
		      strstr(tr, app));
		free(tr);

		/* XDG_CONFIG_HOME/makde/config.json overrides
		 * HOME/.config/makde/config.json. */
		test_write_textf(xdg_cfg, "makde/config.json",
		                 "{\"icons\":{\"places\":"
		                 "{\"folder\":\"places/blue\"}}}\n");
		CHECK(setenv("XDG_CONFIG_HOME", xdg_cfg, 1) == 0);
		test_write_text(trace, "");
		CHECK(theme_run(test_root, "apply", 0, NULL) == 0);
		check_stage_cleaned(last_stage, tmp, data_dir);
		tr = read_text(trace);
		CHECK(tr && strstr(tr, "\tfolder\n") && !strstr(tr, "\t/\n") &&
		      !strstr(tr, "appicon-core\tprepare\t"));
		free(tr);

		unsetenv("XDG_CONFIG_HOME");
		unsetenv("THEME");
		free(host_tbl);
		free(lap);
		free(desk);
	}

	/* Batched prepare-batch sharding and partial failure isolation. */
	{
		long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
		size_t nplaces = (ncpu > 0 ? (size_t)ncpu : 2) * 2 + 2;
		char *batch_tbl = pathf("%s/batch.tsv", tmp);
		FILE *bf = fopen(batch_tbl, "w");
		char *tr;
		size_t k;

		CHECK(bf);
		for (k = 0; k < nplaces; k++)
			fprintf(bf, "place\ttype:batch-%zu\tplaces/red\n", k);
		fprintf(bf, "place\ttype:fail-me\tplaces/red\n");
		CHECK(fclose(bf) == 0);
		CHECK(setenv("THEME", batch_tbl, 1) == 0);
		test_write_text(trace, "");
		CHECK(theme_run(test_root, "apply", 0, NULL) != 0);
		check_stage_cleaned(last_stage, tmp, data_dir);
		tr = read_text(trace);
		CHECK(tr && strstr(tr, "foldericon-core\tprepare-batch\t") &&
		      strstr(tr, "foldericon-core\tapply\t"));
		free(tr);
		unsetenv("THEME");
		free(batch_tbl);
	}

	test_kde_setting_resolution(tmp);
	unsetenv("MKD_THEME_TRACE");
	mkd_remove_tree(tmp, 0);
	free(data_dir);
	free(home);
	free(xdg_cfg);
	free(table);
	free(fstate);
	free(last_stage);
	free(trace);
	free(app);
	puts("PASS: backup-free icon theme staging, dedup, status, restore "
	     "and "
	     "xattr detection");
	return 0;
}
