#include <stdint.h>

#include "helpers.h"

#include "../src/asset-path.h"
#include "../src/util.h"

char *argv0 = "asset-path-test";

static void
clear_theme_env(void)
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
test_legacy_paths(void)
{
	static const struct {
		const char *in, *want;
	} cases[] = {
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
	char buf[PATH_MAX];
	size_t i;

	for (i = 0; i < TEST_LEN(cases); i++) {
		const char *got =
			mkd_asset_path(cases[i].in, buf, sizeof(buf));

		if (cases[i].want)
			CHECK(!strcmp(got, cases[i].want));
		else
			CHECK(got == cases[i].in);
	}
}

static void
test_asset_dir_resolution(const char *tmp)
{
	static const char *const roles[] = { "panel",   "dock", "tasks",
	                                     "buttons", "tray", "icons" };
	char root[PATH_MAX], home[PATH_MAX], xdg[PATH_MAX], data[PATH_MAX];
	char want[PATH_MAX], out[PATH_MAX], path[PATH_MAX];
	size_t i;

	snprintf(root, sizeof(root), "%s/root", tmp);
	snprintf(home, sizeof(home), "%s/home", tmp);
	snprintf(xdg, sizeof(xdg), "%s/xdg", tmp);
	snprintf(data, sizeof(data), "%s/data", tmp);
	test_mkdir_p(root);
	test_mkdir_p(home);

	clear_theme_env();
	unsetenv("HOME");
	CHECK(!mkd_asset_dir(root, NULL, out, sizeof(out)));
	CHECK(!mkd_asset_dir(root, "", out, sizeof(out)));
	CHECK(!mkd_asset_dir(root, "panel", NULL, sizeof(out)));
	CHECK(!mkd_asset_dir(root, "panel", out, 0));
	CHECK(!mkd_asset_dir(root, "panel", out, 4));
	CHECK(!mkd_asset_dir(NULL, "panel", out, sizeof(out)));
	CHECK(!mkd_asset_dir("", "panel", out, sizeof(out)));

	/* Without data dir or existing asset dirs, falls back to
	 * <root>/build/assets/<role>. */
	for (i = 0; i < TEST_LEN(roles); i++) {
		snprintf(want, sizeof(want), "%s/build/assets/%s", root,
		         roles[i]);
		CHECK(mkd_asset_dir(root, roles[i], out, sizeof(out)));
		CHECK(!strcmp(out, want));
	}

	/* With HOME set and no existing dirs, falls back to
	 * HOME/.local/share/makde/assets/<role>. */
	CHECK(setenv("HOME", home, 1) == 0);
	for (i = 0; i < TEST_LEN(roles); i++) {
		snprintf(want, sizeof(want), "%s/.local/share/makde/assets/%s",
		         home, roles[i]);
		CHECK(mkd_asset_dir(root, roles[i], out, sizeof(out)));
		CHECK(!strcmp(out, want));
		CHECK(mkd_asset_dir(NULL, roles[i], out, sizeof(out)));
		CHECK(!strcmp(out, want));
	}

	/* Regular files at any candidate path must not match as directories.
	 */
	snprintf(path, sizeof(path), "%s/.local/share/makde/assets/panel",
	         home);
	test_write_text(path, "not a dir\n");
	snprintf(want, sizeof(want), "%s/build/assets/panel", root);
	test_write_text(want, "not a dir\n");
	snprintf(out, sizeof(out), "%s/assets/panel", root);
	test_write_text(out, "not a dir\n");
	CHECK(mkd_asset_dir(root, "panel", out, sizeof(out)));
	CHECK(!strcmp(out, path));
	unsetenv("HOME");
	CHECK(mkd_asset_dir(root, "panel", out, sizeof(out)));
	CHECK(!strcmp(out, want));
	CHECK(unlink(path) == 0);
	CHECK(unlink(want) == 0);
	snprintf(path, sizeof(path), "%s/assets/panel", root);
	CHECK(unlink(path) == 0);

	/* Existing <root>/assets/<role> (fixture dir) beats non-existent
	 * data dir and non-existent <root>/build/assets/<role>. */
	CHECK(setenv("HOME", home, 1) == 0);
	snprintf(want, sizeof(want), "%s/assets/panel", root);
	test_mkdir_p(want);
	CHECK(mkd_asset_dir(root, "panel", out, sizeof(out)));
	CHECK(!strcmp(out, want));

	/* Existing <root>/build/assets/<role> overrides <root>/assets/<role>.
	 */
	snprintf(want, sizeof(want), "%s/build/assets/panel", root);
	test_mkdir_p(want);
	CHECK(mkd_asset_dir(root, "panel", out, sizeof(out)));
	CHECK(!strcmp(out, want));

	/* Existing HOME/.local/share/makde/assets/<role> overrides
	 * <root>/build/assets/<role>. */
	for (i = 0; i < TEST_LEN(roles); i++) {
		snprintf(want, sizeof(want), "%s/.local/share/makde/assets/%s",
		         home, roles[i]);
		test_mkdir_p(want);
		CHECK(mkd_asset_dir(root, roles[i], out, sizeof(out)));
		CHECK(!strcmp(out, want));
	}

	/* XDG_DATA_HOME/makde/assets/<role> overrides HOME. */
	CHECK(setenv("XDG_DATA_HOME", xdg, 1) == 0);
	snprintf(want, sizeof(want), "%s/makde/assets/panel", xdg);
	test_mkdir_p(want);
	CHECK(mkd_asset_dir(root, "panel", out, sizeof(out)));
	CHECK(!strcmp(out, want));

	/* MKD_DATA_DIR/assets/<role> overrides XDG_DATA_HOME. */
	CHECK(setenv("MKD_DATA_DIR", data, 1) == 0);
	snprintf(want, sizeof(want), "%s/assets/panel", data);
	test_mkdir_p(want);
	CHECK(mkd_asset_dir(root, "panel", out, sizeof(out)));
	CHECK(!strcmp(out, want));
}

static void
test_kde_search_and_settings(const char *tmp)
{
	char home[PATH_MAX], xdg[PATH_MAX], data[PATH_MAX], inst[PATH_MAX];
	char inst_root[PATH_MAX], out[PATH_MAX], path[PATH_MAX],
		want[PATH_MAX];
	char dir[1024];
	size_t idx;
	int rc;

	snprintf(home, sizeof(home), "%s/kde-home", tmp);
	snprintf(xdg, sizeof(xdg), "%s/kde-xdg", tmp);
	snprintf(data, sizeof(data), "%s/kde-data", tmp);
	snprintf(inst, sizeof(inst), "%s/inst", tmp);
	snprintf(inst_root, sizeof(inst_root), "%s/libexec/makde", inst);
	test_mkdir_p(home);
	test_mkdir_p(inst_root);

	clear_theme_env();
	CHECK(setenv("HOME", home, 1) == 0);
	CHECK(setenv("XDG_DATA_HOME", xdg, 1) == 0);
	CHECK(setenv("MKD_DATA_DIR", data, 1) == 0);
	CHECK(setenv("MKD_ROOT", inst_root, 1) == 0);

	for (idx = 0; (rc = mkd_kde_search_dir(idx, dir, sizeof(dir))) >= 0;
	     idx++)
		CHECK(rc == 1);
	CHECK(idx == 8);
	CHECK(mkd_kde_search_dir(8, dir, sizeof(dir)) == -1);

	/* Priority: inst_share < xdg < data < data/kde */
	snprintf(path, sizeof(path), "%s/share/makde/color-schemes/Demo.colors",
	         inst);
	test_write_text(path, "[General]\nName=Inst\n");
	CHECK(mkd_kde_find("color-schemes/Demo.colors", 0, out, sizeof(out)));
	CHECK(!strcmp(out, path));

	snprintf(path, sizeof(path), "%s/color-schemes/Demo.colors", xdg);
	test_write_text(path, "[General]\nName=Xdg\n");
	CHECK(mkd_kde_find("color-schemes/Demo.colors", 0, out, sizeof(out)));
	CHECK(!strcmp(out, path));

	snprintf(path, sizeof(path), "%s/color-schemes/Demo.colors", data);
	test_write_text(path, "[General]\nName=Data\n");
	CHECK(mkd_kde_find("color-schemes/Demo.colors", 0, out, sizeof(out)));
	CHECK(!strcmp(out, path));

	snprintf(path, sizeof(path), "%s/kde/color-schemes/Demo.colors", data);
	test_write_text(path, "[General]\nName=DataKde\n");
	CHECK(mkd_kde_find("color-schemes/Demo.colors", 0, out, sizeof(out)));
	CHECK(!strcmp(out, path));

	snprintf(want, sizeof(want), "%s/kde/plasma/desktoptheme/nord", data);
	test_mkdir_p(want);
	CHECK(mkd_kde_find("plasma/desktoptheme/nord", 1, out, sizeof(out)));
	CHECK(!strcmp(out, want));

	/* Active theme config.json + themes/<name>.json resolution */
	snprintf(path, sizeof(path), "%s/.config/makde/config.json", home);
	test_write_text(path, "{\"theme\": \"test\"}\n");
	snprintf(path, sizeof(path), "%s/.config/makde/themes/test.json",
	         home);
	test_write_text(path, "{\n"
	                      "  \"lookAndFeel\": \"org.test.lnf\",\n"
	                      "  \"plasmaTheme\": \"test-plasma\",\n"
	                      "  \"colorScheme\": \"TestScheme\",\n"
	                      "  \"iconTheme\": \"test-icons\"\n"
	                      "}\n");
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

	/* Fallback to lookAndFeel from theme JSON when direct key omitted */
	snprintf(path, sizeof(path),
	         "%s/plasma/look-and-feel/org.test.lnf/contents/defaults",
	         xdg);
	test_write_text(path, "[plasmarc][Theme]\nname=lnf-plasma\n"
	                      "[kdeglobals][Icons]\nTheme=lnf-icons\n");
	snprintf(path, sizeof(path), "%s/.config/makde/themes/test.json",
	         home);
	test_write_text(path, "{\"lookAndFeel\": \"org.test.lnf\"}\n");
	CHECK(mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme", "name",
	                              "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "lnf-plasma"));
	CHECK(mkd_kde_resolve_setting("MKD_ICON_THEME", "kdeglobals][Icons",
	                              "Theme", "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "lnf-icons"));

	/* MKD_LOOK_AND_FEEL overrides theme JSON */
	snprintf(path, sizeof(path),
	         "%s/kde/plasma/look-and-feel/org.kde.override/contents/"
	         "defaults",
	         data);
	test_write_text(path, "[plasmarc][Theme]\nname=override-plasma\n");
	CHECK(setenv("MKD_LOOK_AND_FEEL", "org.kde.override", 1) == 0);
	CHECK(mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme", "name",
	                              "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "override-plasma"));

	/* Explicit env overrides everything */
	CHECK(setenv("MKD_THEME", "env-plasma", 1) == 0);
	CHECK(mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme", "name",
	                              "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "env-plasma"));

	clear_theme_env();
	snprintf(path, sizeof(path), "%s/.config/makde", home);
	test_rmtree(path);
	CHECK(setenv("HOME", home, 1) == 0);
	CHECK(mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme", "name",
	                              "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "oxygen"));
}

static void
test_config_dir_resolution(const char *tmp)
{
	char home[PATH_MAX], xdg[PATH_MAX], cfg[PATH_MAX];
	char want[PATH_MAX], out[PATH_MAX];

	snprintf(home, sizeof(home), "%s/chome", tmp);
	snprintf(xdg, sizeof(xdg), "%s/cxdg", tmp);
	snprintf(cfg, sizeof(cfg), "%s/ccfg", tmp);

	clear_theme_env();
	unsetenv("HOME");
	CHECK(!mkd_config_dir(NULL, sizeof(out)));
	CHECK(!mkd_config_dir(out, 0));
	CHECK(!mkd_config_dir(out, 4));
	CHECK(!mkd_config_dir(out, sizeof(out)));

	/* HOME/.config/makde */
	CHECK(setenv("HOME", home, 1) == 0);
	CHECK(!mkd_config_dir(out, 4));
	snprintf(want, sizeof(want), "%s/.config/makde", home);
	CHECK(mkd_config_dir(out, sizeof(out)));
	CHECK(!strcmp(out, want));

	/* XDG_CONFIG_HOME/makde overrides HOME */
	CHECK(setenv("XDG_CONFIG_HOME", xdg, 1) == 0);
	snprintf(want, sizeof(want), "%s/makde", xdg);
	CHECK(mkd_config_dir(out, sizeof(out)));
	CHECK(!strcmp(out, want));

	/* MKD_CONFIG_DIR overrides XDG_CONFIG_HOME */
	CHECK(setenv("MKD_CONFIG_DIR", cfg, 1) == 0);
	CHECK(mkd_config_dir(out, sizeof(out)));
	CHECK(!strcmp(out, cfg));
}

int
main(void)
{
	const char *env_tmp = getenv("TMPDIR");
	char tmp[PATH_MAX];

	snprintf(tmp, sizeof(tmp), "%s/mkd-asset-path-XXXXXX",
	         env_tmp && *env_tmp ? env_tmp : "/private/tmp");
	CHECK(mkdtemp(tmp) != NULL);

	test_legacy_paths();
	test_asset_dir_resolution(tmp);
	test_kde_search_and_settings(tmp);
	test_config_dir_resolution(tmp);

	test_rmtree(tmp);
	puts("PASS: runtime asset path and KDE data resolution");
	return 0;
}
