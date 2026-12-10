#include <stdint.h>

#include "helpers.h"

#include "../src/asset-path.h"
#include "../src/util.h"

char *argv0 = "asset-path-test";

static void
clear_theme_env(void)
{
	unsetenv("MAK4_DATA_DIR");
	unsetenv("XDG_DATA_HOME");
	unsetenv("MAK4_ROOT");
	unsetenv("MAK4_LOOK_AND_FEEL");
	unsetenv("MAK4_THEME");
	unsetenv("MAK4_ICON_THEME");
	unsetenv("MAK4_COLOR_SCHEME");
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
			mak4_asset_path(cases[i].in, buf, sizeof(buf));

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
	CHECK(setenv("HOME", home, 1) == 0);
	CHECK(!mak4_asset_dir(root, NULL, out, sizeof(out)));
	CHECK(!mak4_asset_dir(root, "", out, sizeof(out)));
	CHECK(!mak4_asset_dir(root, "panel", NULL, sizeof(out)));
	CHECK(!mak4_asset_dir(root, "panel", out, 0));
	CHECK(!mak4_asset_dir(root, "panel", out, 4));
	CHECK(!mak4_asset_dir(NULL, "panel", out, sizeof(out)));

	for (i = 0; i < TEST_LEN(roles); i++) {
		snprintf(want, sizeof(want), "%s/assets/%s", root, roles[i]);
		CHECK(mak4_asset_dir(root, roles[i], out, sizeof(out)));
		CHECK(!strcmp(out, want));
	}

	/* Regular file under data_dir/assets/panel must not override. */
	snprintf(path, sizeof(path), "%s/.local/share/mak4/assets/panel",
	         home);
	test_write_text(path, "not a dir\n");
	snprintf(want, sizeof(want), "%s/assets/panel", root);
	CHECK(mak4_asset_dir(root, "panel", out, sizeof(out)));
	CHECK(!strcmp(out, want));
	CHECK(unlink(path) == 0);

	/* HOME/.local/share/mak4/assets/<role> */
	for (i = 0; i < TEST_LEN(roles); i++) {
		snprintf(want, sizeof(want), "%s/.local/share/mak4/assets/%s",
		         home, roles[i]);
		test_mkdir_p(want);
		CHECK(mak4_asset_dir(root, roles[i], out, sizeof(out)));
		CHECK(!strcmp(out, want));
	}

	/* XDG_DATA_HOME/mak4/assets/<role> overrides HOME */
	CHECK(setenv("XDG_DATA_HOME", xdg, 1) == 0);
	snprintf(want, sizeof(want), "%s/mak4/assets/panel", xdg);
	test_mkdir_p(want);
	CHECK(mak4_asset_dir(root, "panel", out, sizeof(out)));
	CHECK(!strcmp(out, want));

	/* MAK4_DATA_DIR/assets/<role> overrides XDG_DATA_HOME */
	CHECK(setenv("MAK4_DATA_DIR", data, 1) == 0);
	snprintf(want, sizeof(want), "%s/assets/panel", data);
	test_mkdir_p(want);
	CHECK(mak4_asset_dir(root, "panel", out, sizeof(out)));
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
	snprintf(inst_root, sizeof(inst_root), "%s/libexec/mak4", inst);
	test_mkdir_p(home);
	test_mkdir_p(inst_root);

	clear_theme_env();
	CHECK(setenv("HOME", home, 1) == 0);
	CHECK(setenv("XDG_DATA_HOME", xdg, 1) == 0);
	CHECK(setenv("MAK4_DATA_DIR", data, 1) == 0);
	CHECK(setenv("MAK4_ROOT", inst_root, 1) == 0);

	for (idx = 0; (rc = mak4_kde_search_dir(idx, dir, sizeof(dir))) >= 0;
	     idx++)
		CHECK(rc == 1);
	CHECK(idx == 8);
	CHECK(mak4_kde_search_dir(8, dir, sizeof(dir)) == -1);

	/* Priority: inst_share < xdg < data < data/kde */
	snprintf(path, sizeof(path), "%s/share/mak4/color-schemes/Demo.colors",
	         inst);
	test_write_text(path, "[General]\nName=Inst\n");
	CHECK(mak4_kde_find("color-schemes/Demo.colors", 0, out, sizeof(out)));
	CHECK(!strcmp(out, path));

	snprintf(path, sizeof(path), "%s/color-schemes/Demo.colors", xdg);
	test_write_text(path, "[General]\nName=Xdg\n");
	CHECK(mak4_kde_find("color-schemes/Demo.colors", 0, out, sizeof(out)));
	CHECK(!strcmp(out, path));

	snprintf(path, sizeof(path), "%s/color-schemes/Demo.colors", data);
	test_write_text(path, "[General]\nName=Data\n");
	CHECK(mak4_kde_find("color-schemes/Demo.colors", 0, out, sizeof(out)));
	CHECK(!strcmp(out, path));

	snprintf(path, sizeof(path), "%s/kde/color-schemes/Demo.colors", data);
	test_write_text(path, "[General]\nName=DataKde\n");
	CHECK(mak4_kde_find("color-schemes/Demo.colors", 0, out, sizeof(out)));
	CHECK(!strcmp(out, path));

	snprintf(want, sizeof(want), "%s/kde/plasma/desktoptheme/nord", data);
	test_mkdir_p(want);
	CHECK(mak4_kde_find("plasma/desktoptheme/nord", 1, out, sizeof(out)));
	CHECK(!strcmp(out, want));

	/* Active theme state file resolution */
	snprintf(path, sizeof(path), "%s/theme", data);
	test_write_text(path, "[Theme]\n"
	                      "look_and_feel=org.test.lnf\n"
	                      "plasma_theme=test-plasma\n"
	                      "color_scheme=TestScheme\n"
	                      "icon_theme=test-icons\n");
	CHECK(mak4_kde_resolve_setting("MAK4_THEME", "plasmarc][Theme", "name",
	                               "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "test-plasma"));
	CHECK(mak4_kde_resolve_setting("MAK4_ICON_THEME", "kdeglobals][Icons",
	                               "Theme", "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "test-icons"));
	CHECK(mak4_kde_resolve_setting("MAK4_COLOR_SCHEME",
	                               "kdeglobals][General", "ColorScheme",
	                               "Oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "TestScheme"));

	/* Fallback to look_and_feel from theme state when direct key omitted
	 */
	snprintf(path, sizeof(path),
	         "%s/plasma/look-and-feel/org.test.lnf/contents/defaults",
	         xdg);
	test_write_text(path, "[plasmarc][Theme]\nname=lnf-plasma\n"
	                      "[kdeglobals][Icons]\nTheme=lnf-icons\n");
	snprintf(path, sizeof(path), "%s/theme", data);
	test_write_text(path, "[Theme]\nlook_and_feel=org.test.lnf\n");
	CHECK(mak4_kde_resolve_setting("MAK4_THEME", "plasmarc][Theme", "name",
	                               "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "lnf-plasma"));
	CHECK(mak4_kde_resolve_setting("MAK4_ICON_THEME", "kdeglobals][Icons",
	                               "Theme", "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "lnf-icons"));

	/* MAK4_LOOK_AND_FEEL overrides theme state */
	snprintf(path, sizeof(path),
	         "%s/kde/plasma/look-and-feel/org.kde.override/contents/"
	         "defaults",
	         data);
	test_write_text(path, "[plasmarc][Theme]\nname=override-plasma\n");
	CHECK(setenv("MAK4_LOOK_AND_FEEL", "org.kde.override", 1) == 0);
	CHECK(mak4_kde_resolve_setting("MAK4_THEME", "plasmarc][Theme", "name",
	                               "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "override-plasma"));

	/* Explicit env overrides everything */
	CHECK(setenv("MAK4_THEME", "env-plasma", 1) == 0);
	CHECK(mak4_kde_resolve_setting("MAK4_THEME", "plasmarc][Theme", "name",
	                               "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "env-plasma"));

	clear_theme_env();
	CHECK(setenv("HOME", home, 1) == 0);
	CHECK(mak4_kde_resolve_setting("MAK4_THEME", "plasmarc][Theme", "name",
	                               "oxygen", out, sizeof(out)));
	CHECK(!strcmp(out, "oxygen"));
}

static void
test_backups_dir_resolution(const char *tmp)
{
	char root[PATH_MAX], home[PATH_MAX], xdg[PATH_MAX], data[PATH_MAX];
	char want[PATH_MAX], out[PATH_MAX];

	snprintf(root, sizeof(root), "%s/broot", tmp);
	snprintf(home, sizeof(home), "%s/bhome", tmp);
	snprintf(xdg, sizeof(xdg), "%s/bxdg", tmp);
	snprintf(data, sizeof(data), "%s/bdata", tmp);

	clear_theme_env();
	unsetenv("HOME");
	CHECK(!mak4_backups_dir(root, NULL, sizeof(out)));
	CHECK(!mak4_backups_dir(root, out, 0));
	CHECK(!mak4_backups_dir(root, out, 4));
	CHECK(!mak4_backups_dir(NULL, out, sizeof(out)));
	CHECK(!mak4_backups_dir("", out, sizeof(out)));

	/* Fallback to <root>/backups when no data env/HOME is set */
	snprintf(want, sizeof(want), "%s/backups", root);
	CHECK(mak4_backups_dir(root, out, sizeof(out)));
	CHECK(!strcmp(out, want));

	/* HOME/.local/share/mak4/backups */
	CHECK(setenv("HOME", home, 1) == 0);
	snprintf(want, sizeof(want), "%s/.local/share/mak4/backups", home);
	CHECK(mak4_backups_dir(root, out, sizeof(out)));
	CHECK(!strcmp(out, want));

	/* XDG_DATA_HOME/mak4/backups overrides HOME */
	CHECK(setenv("XDG_DATA_HOME", xdg, 1) == 0);
	snprintf(want, sizeof(want), "%s/mak4/backups", xdg);
	CHECK(mak4_backups_dir(root, out, sizeof(out)));
	CHECK(!strcmp(out, want));

	/* MAK4_DATA_DIR/backups overrides XDG_DATA_HOME */
	CHECK(setenv("MAK4_DATA_DIR", data, 1) == 0);
	snprintf(want, sizeof(want), "%s/backups", data);
	CHECK(mak4_backups_dir(root, out, sizeof(out)));
	CHECK(!strcmp(out, want));
}

int
main(void)
{
	const char *env_tmp = getenv("TMPDIR");
	char tmp[PATH_MAX];

	snprintf(tmp, sizeof(tmp), "%s/mak4-asset-path-XXXXXX",
	         env_tmp && *env_tmp ? env_tmp : "/private/tmp");
	CHECK(mkdtemp(tmp) != NULL);

	test_legacy_paths();
	test_asset_dir_resolution(tmp);
	test_kde_search_and_settings(tmp);
	test_backups_dir_resolution(tmp);

	test_rmtree(tmp);
	puts("PASS: runtime asset path and KDE data resolution");
	return 0;
}
