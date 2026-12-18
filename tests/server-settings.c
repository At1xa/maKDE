/*
 * Pure-C formal verification suite for panel server-settings and CLI setting
 * parsing/formatting (replaces tests/server-settings.lua).
 *
 * Build:
 *   $(C99S) -fblocks -Dmain=mkd_items_cli_main -c src/panel/items-cli.c \
 *       -o build/items-cli-test.o
 *   $(C99S) -Wl,-dead_strip tests/server-settings.c build/items-cli-test.o \
 *       build/surface.o build/dock-frame.o build/spaces.o build/image-uuid.o \
 *       build/config.o build/util.o \
 *       -framework AppKit -framework CoreFoundation -framework CoreGraphics \
 *       -framework ImageIO -lobjc -lz -o build/server-settings-test
 */
#include "helpers.h"
#include "../src/panel/server-settings.c"
#include "../src/panel/preview.h"

/* Weak stubs for UI-only symbols referenced by unused items_cli_main(). */
__attribute__((weak)) Class
mkd_panel_preview_class(void)
{
	return Nil;
}
__attribute__((weak)) Class
mkd_dock_items_class(void)
{
	return Nil;
}
__attribute__((weak)) int
runPanelPreview(id r, int h, double s)
{
	(void)r, (void)h, (void)s;
	return 1;
}
__attribute__((weak)) int
runIntegratedPanel(id r, double s, int h)
{
	(void)r, (void)s, (void)h;
	return 1;
}
__attribute__((weak)) int
panelHostStatus(int m, id p)
{
	(void)m, (void)p;
	return 1;
}
__attribute__((weak)) id
mkd_panel_app_shared(void)
{
	return nil;
}
__attribute__((weak)) int
mkd_dock_plugin_helper_main(const char *p)
{
	(void)p;
	return 1;
}
__attribute__((weak)) int
mkd_try_catch(void (*fn)(void *), void *ctx, void (*on_catch)(id, void *))
{
	(void)on_catch;
	fn(ctx);
	return 0;
}

static int
capture_server_cmd(const char *cmd, const char *root, char *out, size_t cap)
{
	int saved, fd, rc;
	FILE *tmp;
	size_t n;

	fflush(stdout);
	tmp = tmpfile();
	CHECK(tmp != NULL);
	fd = fileno(tmp);
	saved = dup(STDOUT_FILENO);
	CHECK(saved >= 0 && dup2(fd, STDOUT_FILENO) >= 0);
	rc = mkd_panel_server_settings(cmd, root);
	fflush(stdout);
	CHECK(dup2(saved, STDOUT_FILENO) >= 0 && close(saved) == 0);
	rewind(tmp);
	n = fread(out, 1, cap - 1, tmp);
	out[n] = '\0';
	CHECK(fclose(tmp) == 0);
	return rc;
}

static void
strip_nl(char *s)
{
	size_t n = strlen(s);

	while (n > 0 && s[n - 1] == '\n')
		s[--n] = '\0';
}

static id
parse_json_dict(const char *json)
{
	id data = mkd_ns_utf8(STR(json));
	id obj = mkd_json_decode(data, 1UL);

	CHECK(mkd_kind(obj, "NSMutableDictionary"));
	return obj;
}

static void
test_milli_exhaustive(void)
{
	static const struct {
		double in;
		int want;
	} cases[] = {
		{ -INFINITY, 0 },  { -1e30, 0 },    { -1.0, 0 },
		{ -1e-9, 0 },      { -0.0, 0 },     { 0.0, 0 },
		{ 1e-6, 0 },       { 0.0004, 0 },   { 0.0005, 1 },
		{ 0.001, 1 },      { 0.45, 450 },   { 0.6, 600 },
		{ 1.0, 1000 },     { 1.7, 1700 },   { 9.9994, 9999 },
		{ 9.9996, 10000 }, { 10.0, 10000 }, { 10.0004, 10000 },
		{ 10.001, 10000 }, { 1e9, 10000 },  { INFINITY, 0 },
		{ NAN, 0 },
	};
	size_t i;

	for (i = 0; i < TEST_LEN(cases); i++) {
		int got = milli(cases[i].in);

		CHECKF(got == cases[i].want && got >= 0 && got <= 10000,
		       "milli(%g) = %d, want %d", cases[i].in, got,
		       cases[i].want);
	}
}

static void
test_range_parsers(void)
{
	long iv = -999;
	double dv = -999.0;

	/* mkd_panel_parse_int_range boundaries */
	CHECK(mkd_panel_parse_int_range("20", 20, 256, &iv) && iv == 20);
	CHECK(mkd_panel_parse_int_range("256", 20, 256, &iv) && iv == 256);
	CHECK(mkd_panel_parse_int_range("0", 0, 15, &iv) && iv == 0);
	CHECK(mkd_panel_parse_int_range("15", 0, 15, &iv) && iv == 15);
	CHECK(!mkd_panel_parse_int_range("19", 20, 256, &iv));
	CHECK(!mkd_panel_parse_int_range("257", 20, 256, &iv));
	CHECK(!mkd_panel_parse_int_range("-1", 0, 15, &iv));
	CHECK(!mkd_panel_parse_int_range("16", 0, 15, &iv));
	CHECK(!mkd_panel_parse_int_range("", 0, 15, &iv));
	CHECK(!mkd_panel_parse_int_range(NULL, 0, 15, &iv));
	CHECK(!mkd_panel_parse_int_range(" 5", 0, 15, &iv));
	CHECK(!mkd_panel_parse_int_range("5 ", 0, 15, &iv));
	CHECK(!mkd_panel_parse_int_range("5x", 0, 15, &iv));
	CHECK(!mkd_panel_parse_int_range("9999999999999999999999", 0, 100,
	                                 &iv));

	/* mkd_panel_parse_double_range boundaries */
	CHECK(mkd_panel_parse_double_range("0", 0.0, 10.0, 0, &dv) &&
	      dv == 0.0);
	CHECK(!mkd_panel_parse_double_range("0", 0.0, 10.0, 1, &dv));
	CHECK(mkd_panel_parse_double_range("0.001", 0.0, 10.0, 1, &dv) &&
	      fabs(dv - 0.001) < 1e-9);
	CHECK(mkd_panel_parse_double_range("10.0", 0.0, 10.0, 0, &dv) &&
	      dv == 10.0);
	CHECK(!mkd_panel_parse_double_range("10.001", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_panel_parse_double_range("-0.001", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_panel_parse_double_range("NaN", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_panel_parse_double_range("Inf", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_panel_parse_double_range("-Inf", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_panel_parse_double_range("0x1", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_panel_parse_double_range("0X1", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_panel_parse_double_range(" 1.0", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_panel_parse_double_range("1.0x", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_panel_parse_double_range("", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_panel_parse_double_range(NULL, 0.0, 10.0, 0, &dv));
}

static void
check_apply(id cfg, int argc, const char *const *argv, int want_rc)
{
	int rc = mkd_panel_apply_settings(cfg, argc, argv);

	CHECKF(rc == want_rc, "apply(%s) = %d, want %d",
	       argc > 0 && argv ? argv[0] : "(null)", rc, want_rc);
}

static void
check_fmt(id cfg, const char *key, const char *want)
{
	char buf[256];
	int rc = mkd_panel_format_setting(cfg, key, buf, sizeof(buf));

	CHECKF(rc == 0 && !strcmp(buf, want),
	       "format(%s) rc=%d got=%s want=%s", key, rc, buf, want);
}

static void
test_setting_specs(void)
{
	id cfg = mkd_dict();
	char buf[512];
	static const struct {
		const char *key, *val;
		int want_rc;
		const char *want_fmt;
	} single[] = {
		/* size: [20, 256] */
		{ "size", "19", 2, NULL },
		{ "size", "257", 2, NULL },
		{ "size", "abc", 2, NULL },
		{ "size", "20", 0, "20\n" },
		{ "size", "256", 0, "256\n" },
		{ "size", "48", 0, "48\n" },
		/* opacity: adaptive|translucent|opaque */
		{ "opacity", "bogus", 2, NULL },
		{ "opacity", "", 2, NULL },
		{ "opacity", "adaptive", 0, "adaptive\n" },
		{ "opacity", "translucent", 0, "translucent\n" },
		{ "opacity", "opaque", 0, "opaque\n" },
		/* blur: [0, 15] */
		{ "blur", "-1", 2, NULL },
		{ "blur", "16", 2, NULL },
		{ "blur", "off", 2, NULL },
		{ "blur", "0", 0, "0\n" },
		{ "blur", "15", 0, "15\n" },
		{ "blur", "7", 0, "7\n" },
		/* noise: [0, 14] */
		{ "noise", "-1", 2, NULL },
		{ "noise", "15", 2, NULL },
		{ "noise", "0", 0, "0\n" },
		{ "noise", "14", 0, "14\n" },
		{ "noise", "3", 0, "3\n" },
		/* floating: toggle ("0"|"1" only) */
		{ "floating", "maybe", 2, NULL },
		{ "floating", "2", 2, NULL },
		{ "floating", "false", 2, NULL },
		{ "floating", "true", 2, NULL },
		{ "floating", "0", 0, "0\n" },
		{ "floating", "1", 0, "1\n" },
		/* location: top|bottom */
		{ "location", "left", 2, NULL },
		{ "location", "right", 2, NULL },
		{ "location", "bottom", 0, "bottom\n" },
		{ "location", "top", 0, "top\n" },
		/* contrast: 0, 1, reset */
		{ "contrast", "bogus", 2, NULL },
		{ "contrast", "0", 0, "0\n" },
		{ "contrast", "1", 0, "1\n" },
		{ "contrast", "reset", 0, "1\n" },
	};
	size_t i;

	/* Unknown key / bad args / tiny buffer. */
	CHECK(mkd_panel_format_setting(cfg, "bogus", buf, sizeof(buf)) == 2);
	CHECK(mkd_panel_format_setting(NULL, "size", buf, sizeof(buf)) == 1);
	CHECK(mkd_panel_format_setting(cfg, NULL, buf, sizeof(buf)) == 1);
	CHECK(mkd_panel_format_setting(cfg, "opacity", buf, 2) == 1);
	CHECK(mkd_panel_apply_settings(NULL, 2, NULL) == 2);
	{
		const char *bad1[] = { "size" };
		const char *bad2[] = { "size", "40", "blur" };
		const char *bad3[] = { "bogus", "1" };

		check_apply(cfg, 1, bad1, 2);
		check_apply(cfg, 3, bad2, 2);
		check_apply(cfg, 2, bad3, 2);
	}

	/* Exhaustive single-setting bounds. */
	for (i = 0; i < TEST_LEN(single); i++) {
		const char *kv[2] = { single[i].key, single[i].val };

		check_apply(cfg, 2, kv, single[i].want_rc);
		if (single[i].want_fmt)
			check_fmt(cfg, single[i].key, single[i].want_fmt);
	}

	/* Contrast 3-tuple valid boundaries & invalid rejections. */
	{
		const char *c_ok[] = { "contrast", "0.45", "0.6", "1.7" };
		const char *c_lo[] = { "contrast", "0", "0", "0" };
		const char *c_hi[] = { "contrast", "10", "10", "10" };
		const char *c_oob[] = { "contrast", "0.5", "0.5", "10.1" };
		const char *c_neg[] = { "contrast", "-0.1", "0.5", "1.0" };
		const char *c_rst[] = { "contrast", "reset" };
		const char *combo[] = { "size",     "40",  "blur", "5",
		                        "contrast", "0.5", "0.7",  "1.5",
		                        "floating", "0" };

		check_apply(cfg, 4, c_ok, 0);
		check_fmt(cfg, "contrast", "0.45 0.6 1.7\n");
		check_apply(cfg, 4, c_lo, 0);
		check_fmt(cfg, "contrast", "0 0 0\n");
		check_apply(cfg, 4, c_hi, 0);
		check_fmt(cfg, "contrast", "10 10 10\n");
		check_apply(cfg, 4, c_oob, 2);
		check_apply(cfg, 4, c_neg, 2);
		check_apply(cfg, 2, c_rst, 0);
		check_fmt(cfg, "contrast", "1\n");

		check_apply(cfg, (int)TEST_LEN(combo), combo, 0);
		check_fmt(cfg, "size", "40\n");
		check_fmt(cfg, "blur", "5\n");
		check_fmt(cfg, "contrast", "0.5 0.7 1.5\n");
		check_fmt(cfg, "floating", "0\n");

		/* "all" formats every setting spec cleanly. */
		CHECK(mkd_panel_format_setting(cfg, "all", buf, sizeof(buf)) ==
		      0);
		CHECK(strstr(buf, "size 40\n") && strstr(buf, "blur 5\n") &&
		      strstr(buf, "contrast 0.5 0.7 1.5\n") &&
		      strstr(buf, "floating 0\n") &&
		      strstr(buf, "location top\n"));
		CHECK(mkd_panel_format_setting(cfg, "all", buf, 16) == 1);
	}
}

static void
verify_combined_matches_parts(const char *root, int expect_kawase_on)
{
	char bg[128], blur[128], tiling[128], screen[128], combined[512];
	char expected[512];

	CHECK(capture_server_cmd("background", root, bg, sizeof(bg)) == 0);
	CHECK(capture_server_cmd("blur", root, blur, sizeof(blur)) == 0);
	CHECK(capture_server_cmd("tiling", root, tiling, sizeof(tiling)) == 0);
	CHECK(capture_server_cmd("screen", root, screen, sizeof(screen)) == 0);
	CHECK(capture_server_cmd("server-settings", root, combined,
	                         sizeof(combined)) == 0);
	strip_nl(bg);
	strip_nl(blur);
	strip_nl(tiling);
	strip_nl(screen);
	if (expect_kawase_on)
		snprintf(expected, sizeof(expected),
		         "outputs-retire %s %s %s\n"
		         "kawase-on %s\n"
		         "overview-tiling %s\n",
		         bg, tiling, screen, blur, tiling);
	else
		snprintf(expected, sizeof(expected),
		         "outputs-retire %s %s %s\n"
		         "kawase-off\n"
		         "overview-tiling %s\n",
		         bg, tiling, screen, tiling);
	CHECKF(!strcmp(combined, expected),
	       "mismatch:\nexpected:\n%s\nactual:\n%s", expected, combined);
}

static void
test_server_settings_formatting(const char *root)
{
	char dir[PATH_MAX], cfg_path[PATH_MAX], out_path[PATH_MAX];
	char buf[512], file_buf[512];
	const char *orig_cfg_env = getenv("MKD_MENU_CONFIG");
	char saved_cfg_env[PATH_MAX];
	int had_cfg_env = orig_cfg_env != NULL;
	static const char *const invalid[] = {
		"null",
		"{",
		"[]",
		"{\"blurStrength\":-1}",
		"{\"blurStrength\":16}",
		"{\"noiseStrength\":-1}",
		"{\"noiseStrength\":15}",
		"{\"location\":\"left\"}",
		"{\"opacityMode\":\"bogus\"}",
		"{\"contrast\":11}",
		"{\"contrast\":-1}",
		"{\"intensity\":11}",
		"{\"contrastSaturation\":11}",
		"{\"floating\":\"yes\"}",
		"{\"thickness\":-1}",
		"{\"height\":32}",
	};
	size_t i;
	id cfg;

	if (had_cfg_env)
		snprintf(saved_cfg_env, sizeof(saved_cfg_env), "%s",
		         orig_cfg_env);
	test_mkdtemp(dir, sizeof(dir), "mkd-srvset");
	snprintf(cfg_path, sizeof(cfg_path), "%s/config.json", dir);
	snprintf(out_path, sizeof(out_path), "%s/settings.out", dir);
	CHECK(setenv("MKD_MENU_CONFIG", cfg_path, 1) == 0);

	/* Unknown command returns -1. */
	CHECK(mkd_panel_server_settings("not-a-command", root) == -1);

	/* Default empty JSON object. */
	test_write_text(cfg_path, "{}\n");
	verify_combined_matches_parts(root, 1);

	/* Bottom floating panel with custom RGB & blurStrength=1. */
	test_write_text(cfg_path,
	                "{\"location\":\"bottom\",\"floating\":true,"
	                "\"thickness\":48,\"background\":[0.3,0.2,0.1],"
	                "\"blurStrength\":1}\n");
	verify_combined_matches_parts(root, 1);
	CHECK(capture_server_cmd("bar", root, buf, sizeof(buf)) == 0 &&
	      !strcmp(buf, "0\n"));
	CHECK(capture_server_cmd("tiling", root, buf, sizeof(buf)) == 0 &&
	      !strcmp(buf, "0 48\n"));
	CHECK(capture_server_cmd("background", root, buf, sizeof(buf)) == 0 &&
	      !strcmp(buf, "77 51 26\n"));

	/* Top floating panel with custom blur/saturation/noise. */
	test_write_text(cfg_path, "{\"floating\":true,\"thickness\":36,"
	                          "\"blurStrength\":7,\"saturation\":200,"
	                          "\"noiseStrength\":3}\n");
	verify_combined_matches_parts(root, 1);
	CHECK(capture_server_cmd("bar", root, buf, sizeof(buf)) == 0 &&
	      !strcmp(buf, "36\n"));
	CHECK(capture_server_cmd("tiling", root, buf, sizeof(buf)) == 0 &&
	      !strcmp(buf, "36 0\n"));

	/* blurStrength=0 emits kawase-off. */
	test_write_text(cfg_path, "{\"blurStrength\":0}\n");
	verify_combined_matches_parts(root, 0);

	/* Contrast 0 emits identity matrix (1000 1000 1000); 3-tuple exact. */
	test_write_text(cfg_path, "{\"blurStrength\":7,\"noiseStrength\":3,"
	                          "\"backgroundContrast\":false}\n");
	CHECK(capture_server_cmd("blur", root, buf, sizeof(buf)) == 0 &&
	      !strcmp(buf, "7 1000 3 1000 1000\n"));

	test_write_text(cfg_path, "{\"blurStrength\":7,\"noiseStrength\":3,"
	                          "\"backgroundContrast\":true,"
	                          "\"contrast\":0.45,\"intensity\":0.6,"
	                          "\"contrastSaturation\":1.7}\n");
	CHECK(capture_server_cmd("blur", root, buf, sizeof(buf)) == 0 &&
	      !strcmp(buf, "7 1700 3 450 600\n"));

	/* Direct mkd_panel_write_server_settings matches stdout exactly. */
	cfg = parse_json_dict("{\"blurStrength\":7,\"noiseStrength\":3,"
	                      "\"backgroundContrast\":true,\"contrast\":0.45,"
	                      "\"intensity\":0.6,\"contrastSaturation\":1.7}");
	CHECK(mkd_panel_write_server_settings(cfg, root, out_path) == 0);
	CHECK(capture_server_cmd("server-settings", root, buf, sizeof(buf)) ==
	      0);
	test_read_buf(out_path, file_buf, sizeof(file_buf));
	CHECK(!strcmp(file_buf, buf));
	CHECK(unlink(out_path) == 0);

	/* Bad args to mkd_panel_write_server_settings fail with zero write. */
	CHECK(mkd_panel_write_server_settings(NULL, root, out_path) == 1);
	CHECK(mkd_panel_write_server_settings(cfg, NULL, out_path) == 1);
	CHECK(mkd_panel_write_server_settings(cfg, root, NULL) == 1);
	CHECK(mkd_panel_write_server_settings(cfg, root, "") == 1);
	CHECK(!test_exists(out_path));

	/* Unset MKD_MENU_CONFIG falls back to <dir>/config/panel.json. */
	test_write_textf(dir, "config/panel.json", "{\"thickness\":36}\n");
	CHECK(unsetenv("MKD_MENU_CONFIG") == 0);
	CHECK(capture_server_cmd("bar", dir, buf, sizeof(buf)) == 0 &&
	      !strcmp(buf, "36\n"));

	/* Relative MKD_MENU_CONFIG path resolves relative to root. */
	CHECK(setenv("MKD_MENU_CONFIG", "config.json", 1) == 0);
	test_write_text(cfg_path, "{\"thickness\":42}\n");
	CHECK(capture_server_cmd("bar", dir, buf, sizeof(buf)) == 0 &&
	      !strcmp(buf, "42\n"));

	/* Every invalid JSON / config writes zero bytes & returns 1. */
	CHECK(setenv("MKD_MENU_CONFIG", cfg_path, 1) == 0);
	for (i = 0; i < TEST_LEN(invalid); i++) {
		id parsed;

		test_write_text(cfg_path, invalid[i]);
		buf[0] = 'X';
		CHECKF(capture_server_cmd("server-settings", root, buf,
		                          sizeof(buf)) == 1 &&
		               buf[0] == '\0',
		       "invalid JSON emitted output: %s -> %s", invalid[i],
		       buf);
		parsed = mkd_json_decode(mkd_ns_utf8(STR(invalid[i])), 0);
		if (parsed) {
			CHECK(mkd_panel_write_server_settings(parsed, root,
			                                      out_path) == 1);
			CHECK(!test_exists(out_path));
		}
	}
	if (had_cfg_env)
		CHECK(setenv("MKD_MENU_CONFIG", saved_cfg_env, 1) == 0);
	else
		CHECK(unsetenv("MKD_MENU_CONFIG") == 0);
	test_rmtree(dir);
}

int
test_server_settings(void)
{
	char cwd[PATH_MAX];
	void *pool = objc_autoreleasePoolPush();

	CHECK(getcwd(cwd, sizeof(cwd)) != NULL);
	test_milli_exhaustive();
	test_range_parsers();
	test_setting_specs();
	test_server_settings_formatting(cwd);
	objc_autoreleasePoolPop(pool);
	puts("PASS: milli bounds, setting specs, server-settings formatting "
	     "and invalid JSON zero-byte rejection");
	return 0;
}

__attribute__((weak)) int
main(void)
{
	return test_server_settings();
}
