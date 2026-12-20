/*
 * Pure-C formal verification suite for panel server-settings and CLI setting
 * parsing/formatting (replaces tests/server-settings.lua).
 *
 * Build:
 *   $(C99S) -Wl,-dead_strip tests/server-settings.c \
 *       build/surface.o build/dock-frame.o build/spaces.o build/image-uuid.o \
 *       build/config.o build/util.o \
 *       -framework AppKit -framework CoreFoundation -framework CoreGraphics \
 *       -framework ImageIO -lobjc -lz -o build/server-settings-test
 */
#include "helpers.h"
#include "../src/panel/server-settings.c"
#include "../src/panel/preview.h"
#include "../src/util.h"

extern int mkd_setting_apply(CFMutableDictionaryRef, const char *, int,
                             const char *const *);
extern int mkd_setting_format(CFDictionaryRef, const char *, const char *,
                              char *, size_t);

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

	/* mkd_parse_int_range boundaries */
	CHECK(mkd_parse_int_range("20", 20, 256, &iv) && iv == 20);
	CHECK(mkd_parse_int_range("256", 20, 256, &iv) && iv == 256);
	CHECK(mkd_parse_int_range("0", 0, 15, &iv) && iv == 0);
	CHECK(mkd_parse_int_range("15", 0, 15, &iv) && iv == 15);
	CHECK(!mkd_parse_int_range("19", 20, 256, &iv));
	CHECK(!mkd_parse_int_range("257", 20, 256, &iv));
	CHECK(!mkd_parse_int_range("-1", 0, 15, &iv));
	CHECK(!mkd_parse_int_range("16", 0, 15, &iv));
	CHECK(!mkd_parse_int_range("", 0, 15, &iv));
	CHECK(!mkd_parse_int_range(NULL, 0, 15, &iv));
	CHECK(!mkd_parse_int_range(" 5", 0, 15, &iv));
	CHECK(!mkd_parse_int_range("5 ", 0, 15, &iv));
	CHECK(!mkd_parse_int_range("5x", 0, 15, &iv));
	CHECK(!mkd_parse_int_range("9999999999999999999999", 0, 100, &iv));

	/* mkd_parse_double_range boundaries */
	CHECK(mkd_parse_double_range("0", 0.0, 10.0, 0, &dv) && dv == 0.0);
	CHECK(!mkd_parse_double_range("0", 0.0, 10.0, 1, &dv));
	CHECK(mkd_parse_double_range("0.001", 0.0, 10.0, 1, &dv) &&
	      fabs(dv - 0.001) < 1e-9);
	CHECK(mkd_parse_double_range("10.0", 0.0, 10.0, 0, &dv) && dv == 10.0);
	CHECK(!mkd_parse_double_range("10.001", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_parse_double_range("-0.001", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_parse_double_range("NaN", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_parse_double_range("Inf", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_parse_double_range("-Inf", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_parse_double_range("0x1", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_parse_double_range("0X1", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_parse_double_range(" 1.0", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_parse_double_range("1.0x", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_parse_double_range("", 0.0, 10.0, 0, &dv));
	CHECK(!mkd_parse_double_range(NULL, 0.0, 10.0, 0, &dv));
}

static void
check_apply(id cfg, const char *sec, int argc, const char *const *argv,
            int want_rc)
{
	int rc = mkd_setting_apply((CFMutableDictionaryRef)cfg, sec, argc,
	                           argv);

	CHECKF(rc == want_rc, "apply(%s:%s) = %d, want %d", sec,
	       argc > 0 && argv ? argv[0] : "(null)", rc, want_rc);
}

static void
check_fmt(id cfg, const char *sec, const char *key, const char *want)
{
	char buf[256];
	int rc = mkd_setting_format((CFDictionaryRef)cfg, sec, key, buf,
	                            sizeof(buf));

	CHECKF(rc == 0 && !strcmp(buf, want),
	       "format(%s:%s) rc=%d got=%s want=%s", sec, key, rc, buf, want);
}

static void
test_setting_specs(void)
{
	id cfg = mkd_dict();
	char buf[2048];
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
		/* panel shadow, fullscreen-reveal, font, font-size, theme-font
		 */
		{ "shadow", "2", 2, NULL },
		{ "shadow", "0", 0, "0\n" },
		{ "shadow", "1", 0, "1\n" },
		{ "fullscreen-reveal", "0", 0, "0\n" },
		{ "fullscreen-reveal", "1", 0, "1\n" },
		{ "font", "Oxygen Sans", 0, "Oxygen Sans\n" },
		{ "font", "default", 0, "default\n" },
		{ "font-size", "7", 2, NULL },
		{ "font-size", "33", 2, NULL },
		{ "font-size", "16", 0, "16\n" },
		{ "theme-font", "1", 0, "1\n" },
		/* taskManager, globalMenu, systemTray KDE options */
		{ "tasks", "0", 0, "0\n" },
		{ "tasks", "1", 0, "1\n" },
		{ "tasks-spacing", "3", 2, NULL },
		{ "tasks-spacing", "1", 0, "1\n" },
		{ "tasks-badges", "0", 0, "0\n" },
		{ "tasks-tooltips", "0", 0, "0\n" },
		{ "tasks-current-desktop", "1", 0, "1\n" },
		{ "tasks-minimized", "1", 0, "1\n" },
		{ "tasks-middle-click", "bogus", 2, NULL },
		{ "tasks-middle-click", "close", 0, "close\n" },
		{ "menu", "0", 0, "0\n" },
		{ "menu-compact", "1", 0, "1\n" },
		{ "tray", "0", 0, "0\n" },
		{ "tray-spacing", "3", 2, NULL },
		{ "tray-spacing", "0", 0, "0\n" },
		{ "tray-scale", "1", 0, "1\n" },
		{ "tray-reverse", "1", 0, "1\n" },
		{ "tray-show-all", "1", 0, "1\n" },
	};
	size_t i;

	/* Unknown key / bad args / tiny buffer. */
	CHECK(mkd_setting_format((CFDictionaryRef)cfg, "panel", "bogus", buf,
	                         sizeof(buf)) == 2);
	CHECK(mkd_setting_format(NULL, "panel", "size", buf, sizeof(buf)) ==
	      1);
	CHECK(mkd_setting_format((CFDictionaryRef)cfg, "panel", NULL, buf,
	                         sizeof(buf)) == 1);
	CHECK(mkd_setting_format((CFDictionaryRef)cfg, "panel", "opacity", buf,
	                         2) == 1);
	CHECK(mkd_setting_apply(NULL, "panel", 2, NULL) == 2);
	{
		const char *bad1[] = { "size" };
		const char *bad2[] = { "size", "40", "blur" };
		const char *bad3[] = { "bogus", "1" };

		check_apply(cfg, "panel", 1, bad1, 2);
		check_apply(cfg, "panel", 3, bad2, 2);
		check_apply(cfg, "panel", 2, bad3, 2);
	}

	/* Exhaustive single-setting bounds. */
	for (i = 0; i < TEST_LEN(single); i++) {
		const char *kv[2] = { single[i].key, single[i].val };

		check_apply(cfg, "panel", 2, kv, single[i].want_rc);
		if (single[i].want_fmt)
			check_fmt(cfg, "panel", single[i].key,
			          single[i].want_fmt);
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

		check_apply(cfg, "panel", 4, c_ok, 0);
		check_fmt(cfg, "panel", "contrast", "0.45 0.6 1.7\n");
		check_apply(cfg, "panel", 4, c_lo, 0);
		check_fmt(cfg, "panel", "contrast", "0 0 0\n");
		check_apply(cfg, "panel", 4, c_hi, 0);
		check_fmt(cfg, "panel", "contrast", "10 10 10\n");
		check_apply(cfg, "panel", 4, c_oob, 2);
		check_apply(cfg, "panel", 4, c_neg, 2);
		check_apply(cfg, "panel", 2, c_rst, 0);
		check_fmt(cfg, "panel", "contrast", "1\n");

		check_apply(cfg, "panel", (int)TEST_LEN(combo), combo, 0);
		check_fmt(cfg, "panel", "size", "40\n");
		check_fmt(cfg, "panel", "blur", "5\n");
		check_fmt(cfg, "panel", "contrast", "0.5 0.7 1.5\n");
		check_fmt(cfg, "panel", "floating", "0\n");

		/* "all" formats every setting spec cleanly. */
		CHECK(mkd_setting_format((CFDictionaryRef)cfg, "panel", "all",
		                         buf, sizeof(buf)) == 0);
		CHECK(strstr(buf, "size 40\n") && strstr(buf, "blur 5\n") &&
		      strstr(buf, "contrast 0.5 0.7 1.5\n") &&
		      strstr(buf, "floating 0\n") &&
		      strstr(buf, "location top\n"));
		CHECK(mkd_setting_format((CFDictionaryRef)cfg, "panel", "all",
		                         buf, 16) == 1);
	}

	/* Menubar section shares the same spec table (size 20..64, no
	 * location, floating defaults to 0). */
	{
		id mb = mkd_dict();
		const char *mb_ok[] = { "size",     "32",  "blur", "8",
		                        "contrast", "0.4", "0.8",  "1.6" };
		const char *mb_big[] = { "size", "65" };
		const char *mb_loc[] = { "location", "bottom" };

		check_fmt(mb, "menubar", "size", "24\n");
		check_fmt(mb, "menubar", "floating", "0\n");
		check_apply(mb, "menubar", 2, mb_big, 2);
		check_apply(mb, "menubar", 2, mb_loc, 2);
		check_apply(mb, "menubar", (int)TEST_LEN(mb_ok), mb_ok, 0);
		check_fmt(mb, "menubar", "size", "32\n");
		check_fmt(mb, "menubar", "blur", "8\n");
		check_fmt(mb, "menubar", "contrast", "0.4 0.8 1.6\n");
		CHECK(mkd_setting_format((CFDictionaryRef)mb, "menubar", "all",
		                         buf, sizeof(buf)) == 0 &&
		      strstr(buf, "size 32\n") && !strstr(buf, "location "));
	}
}

static void
check_server_settings(const char *root, const char *want_rgb, long want_top,
                      long want_bot, const char *want_kawase)
{
	char combined[512], expected[512], auto_kw[128];
	CGDirectDisplayID main_did = CGMainDisplayID();
	CGRect scr = CGDisplayBounds(main_did);

	CHECK(main_did && !CGRectIsEmpty(scr));
	CHECK(capture_server_cmd("server-settings", root, combined,
	                         sizeof(combined)) == 0);
	if (!want_kawase) {
		id cfg = mkd_surface_configuration(STR(root), 0);
		id res = MSG(id, MSG(id, cfg, "mutableCopy"), "autorelease");
		char assets[1024];
		struct mkd_blur b;

		if (!mkd_get(res, "panelAssets") &&
		    mkd_asset_dir(root, "panel", assets, sizeof(assets)))
			mkd_put(res, "panelAssets", STR(assets));
		b = mkd_surface_blur(res);
		if (b.strength <= 0)
			snprintf(auto_kw, sizeof(auto_kw), "kawase-off");
		else
			snprintf(auto_kw, sizeof(auto_kw),
			         "kawase-on %d %d %d %d %d", b.strength,
			         milli(b.contrast.enabled ?
			                       b.contrast.saturation :
			                       1.0),
			         b.noise,
			         milli(b.contrast.enabled ?
			                       b.contrast.contrast :
			                       1.0),
			         milli(b.contrast.enabled ?
			                       b.contrast.intensity :
			                       1.0));
		want_kawase = auto_kw;
	}
	snprintf(expected, sizeof(expected),
	         "outputs-retire %s %ld %ld %ld %ld %lu\n"
	         "%s\n"
	         "overview-tiling %ld %ld\n",
	         want_rgb, want_top, want_bot, lround(scr.size.width),
	         lround(scr.size.height), (unsigned long)main_did, want_kawase,
	         want_top, want_bot);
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
		"{\"taskManager\":1}",
		"{\"taskManager\":{\"iconSpacing\":3}}",
		"{\"taskManager\":{\"middleClickAction\":\"bogus\"}}",
		"{\"globalMenu\":{\"compactView\":\"yes\"}}",
		"{\"systemTray\":{\"iconSpacing\":-1}}",
		"{\"systemTray\":{\"hiddenItems\":\"siri\"}}",
		"{\"systemTray\":{\"shownItems\":[1]}}",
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

	/* Unknown and retired single-field commands return -1. */
	{
		static const char *const rejected[] = {
			"not-a-command", "background", "bar",
			"blur",          "tiling",     "screen",
		};
		for (i = 0; i < TEST_LEN(rejected); i++)
			CHECK(mkd_panel_server_settings(rejected[i], root) ==
			      -1);
	}

	/* Default empty JSON object inherits panel.json thickness (48). */
	test_write_text(cfg_path, "{}\n");
	check_server_settings(root, "41 46 51", 48, 0, NULL);

	/* Bottom floating panel with custom RGB & blurStrength=1. */
	test_write_text(cfg_path,
	                "{\"location\":\"bottom\",\"floating\":true,"
	                "\"thickness\":48,\"background\":[0.3,0.2,0.1],"
	                "\"blurStrength\":1,\"backgroundContrast\":false}\n");
	check_server_settings(root, "77 51 26", 0, 48,
	                      "kawase-on 1 1000 5 1000 1000");

	/* Top floating panel with custom blur/saturation/noise. */
	test_write_text(cfg_path, "{\"floating\":true,\"thickness\":36,"
	                          "\"blurStrength\":7,\"saturation\":200,"
	                          "\"noiseStrength\":3,"
	                          "\"backgroundContrast\":false}\n");
	check_server_settings(root, "41 46 51", 36, 0,
	                      "kawase-on 7 2000 3 1000 1000");

	/* blurStrength=0 emits kawase-off. */
	test_write_text(cfg_path, "{\"blurStrength\":0}\n");
	check_server_settings(root, "41 46 51", 24, 0, "kawase-off");

	/* Contrast 0 emits identity matrix (1000 1000 1000); 3-tuple exact. */
	test_write_text(cfg_path, "{\"blurStrength\":7,\"noiseStrength\":3,"
	                          "\"backgroundContrast\":false}\n");
	check_server_settings(root, "41 46 51", 24, 0,
	                      "kawase-on 7 1000 3 1000 1000");

	test_write_text(cfg_path, "{\"blurStrength\":7,\"noiseStrength\":3,"
	                          "\"backgroundContrast\":true,"
	                          "\"contrast\":0.45,\"intensity\":0.6,"
	                          "\"contrastSaturation\":1.7}\n");
	check_server_settings(root, "41 46 51", 24, 0,
	                      "kawase-on 7 1700 3 450 600");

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
	check_server_settings(dir, "41 46 51", 36, 0,
	                      "kawase-on 15 1000 5 1000 1000");

	/* Relative MKD_MENU_CONFIG path resolves relative to root. */
	CHECK(setenv("MKD_MENU_CONFIG", "config.json", 1) == 0);
	test_write_text(cfg_path, "{\"thickness\":42}\n");
	check_server_settings(dir, "41 46 51", 42, 0,
	                      "kawase-on 15 1000 5 1000 1000");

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
