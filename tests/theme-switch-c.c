/* Offline unit tests for src/theme-switch.c. */
#include "../src/theme-switch.c"
#include "helpers.h"

char *argv0 = "theme-switch-c-test";

static int
run_switch_captured(const char *root, const char *self, const char *cfg,
                    const char *data_dir, const char *home,
                    const char *path_env, const char *extra_key,
                    const char *extra_val, int argc, char **argv, char **out,
                    char **err)
{
	int p_out[2] = { -1, -1 }, p_err[2] = { -1, -1 };
	pid_t pid;

	CHECK(pipe(p_out) == 0 && pipe(p_err) == 0);
	fflush(NULL);
	pid = fork();
	CHECK(pid >= 0);
	if (!pid) {
		int rc;

		close(p_out[0]);
		close(p_err[0]);
		CHECK(dup2(p_out[1], STDOUT_FILENO) >= 0);
		CHECK(dup2(p_err[1], STDERR_FILENO) >= 0);
		close(p_out[1]);
		close(p_err[1]);
		CHECK(setenv("HOME", home, 1) == 0);
		CHECK(setenv("PATH", path_env, 1) == 0);
		CHECK(setenv("MAK4_DATA_DIR", data_dir, 1) == 0);
		CHECK(setenv("MAK4_CONFIG_DIR", cfg, 1) == 0);
		unsetenv("XDG_DATA_HOME");
		unsetenv("MAK4_THEME_NO_RELOAD");
		unsetenv("MAK4_VERBOSE");
		unsetenv("MAK4_LOOK_AND_FEEL");
		unsetenv("MAK4_THEME");
		unsetenv("MAK4_COLOR_SCHEME");
		unsetenv("MAK4_ICON_THEME");
		if (extra_key && extra_val)
			CHECK(setenv(extra_key, extra_val, 1) == 0);
		rc = mak4_theme_switch(root, self, cfg, argc, argv);
		fflush(NULL);
		_exit(rc);
	}
	close(p_out[1]);
	close(p_err[1]);
	*out = read_descriptor(p_out[0], 1);
	*err = read_descriptor(p_err[0], 1);
	close(p_out[0]);
	close(p_err[0]);
	return test_wait_pid(pid);
}

static int
near_rgb_json(const struct jval *obj, const char *key, int r, int g, int b)
{
	double c[3];
	double er = (double)r / 255.0;
	double eg = (double)g / 255.0;
	double eb = (double)b / 255.0;

	if (!copy_json_color(obj, key, c))
		return 0;
	return (c[0] - er > -0.003 && c[0] - er < 0.003) &&
	       (c[1] - eg > -0.003 && c[1] - eg < 0.003) &&
	       (c[2] - eb > -0.003 && c[2] - eb < 0.003);
}

static void
write_mock_exporters(const char *build_dir, const char *calls_log)
{
	char *p, *body;

	p = pathf("%s/panel-export", build_dir);
	body = pathf(
		"#!/bin/sh\n"
		"echo \"panel-export $*\" >> '%s'\n"
		"out=\"\"; for a in \"$@\"; do prev=\"$out\"; out=\"$a\"; "
		"done\n"
		"mkdir -p \"$out\"\n"
		"printf 'frame\\tsouth\\t0\\n' > \"$out/pieces.tsv\"\n",
		calls_log);
	test_write_exec(p, body);
	free(p);
	free(body);

	p = pathf("%s/tasks-export", build_dir);
	body = pathf("#!/bin/sh\n"
	             "echo \"tasks-export $*\" >> '%s'\n"
	             "out=\"\"; for a in \"$@\"; do out=\"$a\"; done\n"
	             "mkdir -p \"$out\"\n"
	             "printf 'frame\\tnormal\\t0\\n' > \"$out/pieces.tsv\"\n",
	             calls_log);
	test_write_exec(p, body);
	free(p);
	free(body);

	p = pathf("%s/buttons-export", build_dir);
	body = pathf("#!/bin/sh\n"
	             "echo \"buttons-export $*\" >> '%s'\n"
	             "mkdir -p \"$1\"\n"
	             "printf 'PNG' > \"$1/close_active@2x.png\"\n",
	             calls_log);
	test_write_exec(p, body);
	free(p);
	free(body);

	p = pathf("%s/aurorae-export", build_dir);
	body = pathf("#!/bin/sh\n"
	             "echo \"aurorae-export $*\" >> '%s'\n"
	             "out=\"\"; for a in \"$@\"; do out=\"$a\"; done\n"
	             "mkdir -p \"$out\"\n"
	             "printf 'PNG' > \"$out/close_active@2x.png\"\n",
	             calls_log);
	test_write_exec(p, body);
	free(p);
	free(body);

	p = pathf("%s/icon-export", build_dir);
	body = pathf("#!/bin/sh\n"
	             "echo \"icon-export $*\" >> '%s'\n"
	             "out=\"\"; nxt=0\n"
	             "for a in \"$@\"; do\n"
	             "  if [ \"$nxt\" = 1 ]; then out=\"$a\"; nxt=0; fi\n"
	             "  [ \"$a\" = '--out' ] && nxt=1\n"
	             "done\n"
	             "mkdir -p \"$out\"\n"
	             "if [ \"$1\" = tray ]; then\n"
	             "  printf 'text=17,34,51\\n' > \"$out/colors\"\n"
	             "else\n"
	             "  mkdir -p \"$out/places/folder\"\n"
	             "  printf 'PNG' > \"$out/places/folder/256.png\"\n"
	             "fi\n",
	             calls_log);
	test_write_exec(p, body);
	free(p);
	free(body);
}

static void
test_accent_and_tarballs(void)
{
	int has = 0, rgb[3] = { 0 };
	char hex[8] = "";
	const struct kde_source *s;

	CHECK(parse_accent_spec("#3DAEE9", &has, hex, rgb) == 0 && has == 1);
	CHECK(!strcmp(hex, "#3daee9"));
	CHECK(rgb[0] == 61 && rgb[1] == 174 && rgb[2] == 233);

	CHECK(parse_accent_spec(" 61 , 174 , 233 ", &has, hex, rgb) == 0 &&
	      has == 1 && !strcmp(hex, "#3daee9"));
	CHECK(parse_accent_spec("none", &has, hex, rgb) == 0 && has == 0 &&
	      hex[0] == '\0');
	CHECK(parse_accent_spec("#12345z", &has, hex, rgb) < 0);
	CHECK(parse_accent_spec("256,0,0", &has, hex, rgb) < 0);

	s = find_tarball("libplasma");
	CHECK(s && !strcmp(s->ver, "v6.8.4") && strstr(s->url, "v6.8.4"));
	s = find_tarball("breeze");
	CHECK(s && !strcmp(s->ver, "v6.8.4") && strstr(s->url, "v6.8.4"));
	s = find_tarball("oxygen");
	CHECK(s && !strcmp(s->ver, "v6.8.4") && strstr(s->url, "v6.8.4"));
	s = find_tarball("breeze-icons");
	CHECK(s && !strcmp(s->ver, "v6.32.0") && strstr(s->url, "v6.32.0"));
	s = find_tarball("oxygen-icons");
	CHECK(s && !strcmp(s->ver, "v6.32.0") && strstr(s->url, "v6.32.0"));
}

static void
test_status_list_and_bundled(const char *tmp)
{
	char *root, *data, *cfg, *home, *poison, *path_env;
	char *out, *err, *out2, *err2;
	char *p;

	root = pathf("%s/sroot", tmp);
	data = pathf("%s/sdata", tmp);
	cfg = pathf("%s/scfg", tmp);
	home = pathf("%s/shome", tmp);
	poison = pathf("%s/spoison", tmp);
	mkdir_p(data);
	mkdir_p(home);

	p = pathf("%s/make", poison);
	test_write_exec(p, "#!/bin/sh\necho POISON_MAKE >&2\nexit 99\n");
	free(p);
	p = pathf("%s/curl", poison);
	test_write_exec(p, "#!/bin/sh\necho POISON_CURL >&2\nexit 99\n");
	free(p);
	path_env =
		pathf("%s:%s", poison, getenv("PATH") ? getenv("PATH") : "");

	test_write_textf(root, "config/panel.json",
	                 "{\n"
	                 "  \"background\": [0.16, 0.18, 0.2],\n"
	                 "  \"text\": [0.9, 0.9, 0.9],\n"
	                 "  \"selection\": [0.22, 0.4, 0.6],\n"
	                 "  \"selectionText\": [0.9, 0.9, 0.9],\n"
	                 "  \"thickness\": 48\n"
	                 "}\n");
	test_write_textf(cfg, "panel.json",
	                 "{\n"
	                 "  \"background\": [0.9, 0.9, 0.9],\n"
	                 "  \"text\": [0.1, 0.1, 0.1],\n"
	                 "  \"selection\": [0.2, 0.4, 0.8],\n"
	                 "  \"selectionText\": [1, 1, 1],\n"
	                 "  \"thickness\": 52,\n"
	                 "  \"floating\": true\n"
	                 "}\n");
	test_write_textf(root, "assets/panel/pieces.tsv", "frame\tsouth\t0\n");
	test_write_textf(root, "assets/tasks/pieces.tsv",
	                 "frame\tnormal\t0\n");
	test_write_textf(root, "assets/icons/places/folder/256.png", "PNG");

	/* Help */
	{
		char *a[1] = { "-h" };

		CHECK(run_switch_captured(root, "mak4", cfg, data, home,
		                          path_env, NULL, NULL, 1, a, &out,
		                          &err) == 0);
		CHECK(strstr(out, "--accent") && strstr(out, "--rebuild") &&
		      !*err);
		free(out);
		free(err);
	}

	/* Default status matches explicit status */
	{
		char *a_st[1] = { "status" };

		CHECK(run_switch_captured(root, "mak4", cfg, data, home,
		                          path_env, NULL, NULL, 0, NULL, &out,
		                          &err) == 0);
		CHECK(run_switch_captured(root, "mak4", cfg, data, home,
		                          path_env, NULL, NULL, 1, a_st, &out2,
		                          &err2) == 0);
		CHECK(!strcmp(out, out2) && strstr(out, "(bundled)") &&
		      !strstr(out, "  panel:") &&
		      !strstr(out, "Panel config:"));
		free(out);
		free(err);
		free(out2);
		free(err2);
	}

	/* Verbose status */
	{
		char *a[2] = { "status", "-v" };

		CHECK(run_switch_captured(root, "mak4", cfg, data, home,
		                          path_env, NULL, NULL, 2, a, &out,
		                          &err) == 0);
		CHECK(strstr(out, "  panel: ") &&
		      strstr(out, "Panel config: ") &&
		      strstr(out, "  selectionText: "));

		CHECK(run_switch_captured(root, "mak4", cfg, data, home,
		                          path_env, "MAK4_VERBOSE", "1", 0,
		                          NULL, &out2, &err2) == 0);
		CHECK(!strcmp(out2, out));
		free(out);
		free(err);
		free(out2);
		free(err2);
	}

	/* Custom themes discovered in ~/.local/share/plasma/desktoptheme/ */
	test_write_textf(
		home, ".local/share/plasma/desktoptheme/custom-plasma/colors",
		"[Colors:Window]\nBackgroundNormal=1,2,3\n");
	test_write_textf(data, "kde/color-schemes/CustomScheme.colors",
	                 "[Colors:Window]\nBackgroundNormal=4,5,6\n");
	{
		char *a[1] = { "list" };

		CHECK(run_switch_captured(root, "mak4", cfg, data, home,
		                          path_env, NULL, NULL, 1, a, &out,
		                          &err) == 0);
		CHECK(strstr(out, "oxygen [downloadable]") != NULL);
		CHECK(strstr(out, "breeze [downloadable]") != NULL);
		CHECK(strstr(out, "breeze-light [downloadable]") != NULL);
		CHECK(strstr(out, "breeze-dark [downloadable]") != NULL);
		CHECK(strstr(out, "custom-plasma") != NULL);
		CHECK(strstr(out, "CustomScheme") != NULL);
		CHECK(!strstr(out, "(none)"));
		free(out);
		free(err);
	}

	/* Bundled oxygen fast path clears user assets and avoids curl/make */
	test_write_textf(data, "assets/panel/stale.txt", "stale");
	{
		char *a[2] = { "oxygen", "--no-reload" };

		CHECK(run_switch_captured(root, "mak4", cfg, data, home,
		                          path_env, NULL, NULL, 2, a, &out,
		                          &err) == 0);
		CHECK(strstr(out,
		             "Loading theme oxygen from bundled assets...") !=
		      NULL);
		CHECK(strstr(out, "Theme: oxygen") != NULL);
		CHECK(test_absentf(data, "assets/panel/stale.txt"));
		CHECK(!strstr(err, "POISON_"));
		free(out);
		free(err);
	}

	/* Invalid accent returns error code 2 */
	{
		char *a[3] = { "oxygen", "--accent", "badcolor" };

		CHECK(run_switch_captured(root, "mak4", cfg, data, home,
		                          path_env, NULL, NULL, 3, a, &out,
		                          &err) == 2);
		CHECK(strstr(err, "invalid --accent") != NULL);
		free(out);
		free(err);
	}

	free(path_env);
	free(root);
	free(data);
	free(cfg);
	free(home);
	free(poison);
}

static void
test_export_cache_and_reload(const char *tmp)
{
	char *root, *data, *cfg, *home, *calls_log, *bdir, *kde;
	char *fake_self, *reload_log, *out, *err, *raw;
	const char *path_env = getenv("PATH") ? getenv("PATH") : "/usr/bin";
	struct jval *pj, *mj;

	root = pathf("%s/eroot", tmp);
	data = pathf("%s/edata", tmp);
	cfg = pathf("%s/ecfg", tmp);
	home = pathf("%s/ehome", tmp);
	calls_log = pathf("%s/exporters.log", tmp);
	reload_log = pathf("%s/reload.log", tmp);
	bdir = pathf("%s/build", root);
	kde = pathf("%s/kde", data);
	fake_self = pathf("%s/fake-mak4", tmp);
	mkdir_p(home);

	write_mock_exporters(bdir, calls_log);
	test_write_textf(root, "themes/oxygen.tsv",
	                 "place\tfolder\tplaces/folder\tnote\n");
	test_write_textf(root, "config/panel.json", "{}\n");
	test_write_textf(cfg, "panel.json",
	                 "{\n"
	                 "  \"background\": [0.9, 0.9, 0.9],\n"
	                 "  \"text\": [0.1, 0.1, 0.1],\n"
	                 "  \"selection\": [0.2, 0.4, 0.8],\n"
	                 "  \"selectionText\": [1, 1, 1],\n"
	                 "  \"thickness\": 52,\n"
	                 "  \"floating\": true,\n"
	                 "  \"clock\": {\"format\": \"HH:mm\"}\n"
	                 "}\n");
	test_write_textf(
		cfg, "menubar.json",
		"{\n  \"thickness\": 24,\n  \"floating\": false\n}\n");

	test_write_textf(
		kde, "plasma/desktoptheme/synth/widgets/panel-background.svg",
		"<svg/>");
	test_write_textf(kde, "plasma/desktoptheme/synth/colors",
	                 "[Colors:Window]\nForegroundNormal=17,34,51\n"
	                 "BackgroundNormal=204,221,238\n");
	test_write_textf(
		kde,
		"plasma/look-and-feel/org.example.synth/contents/defaults",
		"[plasmarc][Theme]\nname=synth\n"
		"[kdeglobals][General]\nColorScheme=SynthColor\n"
		"[kdeglobals][Icons]\nTheme=synth-icons\n");
	test_write_textf(kde, "color-schemes/SynthColor.colors",
	                 "[Colors:Window]\nForegroundNormal=17,34,51\n"
	                 "BackgroundNormal=204,221,238\n"
	                 "[Colors:Selection]\nBackgroundNormal=10,20,30\n"
	                 "ForegroundNormal=240,245,250\n");
	test_write_textf(kde, "icons/synth-icons/index.theme",
	                 "[Icon Theme]\nName=Synth\n");
	test_write_textf(kde, "aurorae/themes/synth-deco/close.svg", "<svg/>");

	/* Full export with --accent + --decoration */
	{
		char *a[6] = {
			"org.example.synth", "--accent",   "#3DAEE9",
			"--decoration",      "synth-deco", "--no-reload"
		};

		CHECK(run_switch_captured(root, fake_self, cfg, data, home,
		                          path_env, NULL, NULL, 6, a, &out,
		                          &err) == 0);
		CHECK(strstr(out, "[1/5] Exporting panel frames...") != NULL);
		CHECK(strstr(out, "[2/5] Exporting task frames...") != NULL);
		CHECK(strstr(out, "[3/5] Exporting window buttons...") !=
		      NULL);
		CHECK(strstr(out, "[4/5] Exporting tray and app icons...") !=
		      NULL);
		CHECK(strstr(out, "[5/5] Applying theme...") != NULL);
		CHECK(strstr(out,
		             "Theme: org.example.synth (accent #3daee9)") !=
		      NULL);
		free(out);
		free(err);
	}

	raw = test_read_alloc(calls_log, NULL);
	CHECK(strstr(raw, "panel-export --data-dir ") != NULL);
	CHECK(strstr(raw, "--scheme-colors ") != NULL);
	CHECK(strstr(raw, "--accent #3daee9") != NULL);
	CHECK(strstr(raw, "tasks-export --data-dir ") != NULL);
	CHECK(strstr(raw, "--frames") == NULL);
	CHECK(strstr(raw, "aurorae-export --colors ") != NULL);
	CHECK(strstr(raw, "icon-export tray --plasma ") != NULL);
	CHECK(strstr(raw, " --icons ") != NULL);
	CHECK(strstr(raw, "icon-export icons --icons ") != NULL);
	CHECK(strstr(raw, "icon-export tray --root") == NULL);
	CHECK(strstr(raw, "--table ") != NULL);
	free(raw);

	/* Verify panel.json & menubar.json colors + preserved non-color keys
	 */
	{
		char *pp = pathf("%s/panel.json", cfg);
		char *mp = pathf("%s/menubar.json", cfg);

		raw = test_read_alloc(pp, NULL);
		pj = json_decode(raw);
		free(raw);
		CHECK(pj && near_rgb_json(pj, "background", 204, 221, 238));
		CHECK(near_rgb_json(pj, "text", 17, 34, 51));
		CHECK(near_rgb_json(pj, "selection", 61, 174, 233));
		CHECK(json_get(pj, "thickness")->nval == 52);
		CHECK(json_get(pj, "floating")->bval == 1);
		CHECK(!strcmp(json_get(json_get(pj, "clock"), "format")->sval,
		              "HH:mm"));
		jfree(pj);

		raw = test_read_alloc(mp, NULL);
		mj = json_decode(raw);
		free(raw);
		CHECK(mj && near_rgb_json(mj, "selection", 61, 174, 233));
		CHECK(json_get(mj, "thickness")->nval == 24);
		jfree(mj);
		free(pp);
		free(mp);
	}

	/* Verify cache hit skips exporters */
	test_write_text(calls_log, "");
	test_write_textf(data, "assets/panel/pieces.tsv", "stale");
	{
		char *a[6] = {
			"org.example.synth", "--accent",   "#3daee9",
			"--decoration",      "synth-deco", "--no-reload"
		};

		CHECK(run_switch_captured(root, fake_self, cfg, data, home,
		                          path_env, NULL, NULL, 6, a, &out,
		                          &err) == 0);
		CHECK(strstr(out, "Loading theme org.example.synth from ") !=
		      NULL);
		CHECK(strstr(out, "[1/5]") == NULL);
		free(out);
		free(err);
	}
	raw = test_read_alloc(calls_log, NULL);
	CHECK(*raw == '\0');
	free(raw);

	/* Verify --rebuild bypasses cache */
	{
		char *a[7] = { "org.example.synth", "--accent",   "#3daee9",
		               "--decoration",      "synth-deco", "--rebuild",
		               "--no-reload" };

		CHECK(run_switch_captured(root, fake_self, cfg, data, home,
		                          path_env, NULL, NULL, 7, a, &out,
		                          &err) == 0);
		CHECK(strstr(out, "[1/5] Exporting panel frames...") != NULL);
		free(out);
		free(err);
	}
	raw = test_read_alloc(calls_log, NULL);
	CHECK(strstr(raw, "panel-export") != NULL);
	free(raw);

	/* Selective reload with fake_self: nothing active -> not invoked */
	{
		char *body = pathf("#!/bin/sh\necho \"$*\" >> '%s'\nexit 0\n",
		                   reload_log);
		char *tmp_state =
			pathf("%s/mak4",
			      getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
		char *p_pend = pathf("%s/panel/restore.pending", tmp_state);
		char *p_bg = pathf("%s/on/dock-background", tmp_state);
		char *a[5] = { "org.example.synth", "--accent", "#3daee9",
		               "--decoration", "synth-deco" };

		test_write_exec(fake_self, body);
		free(body);
		test_rmtree(tmp_state);
		test_write_text(reload_log, "");

		CHECK(run_switch_captured(root, fake_self, cfg, data, home,
		                          path_env, NULL, NULL, 5, a, &out,
		                          &err) == 0);
		CHECK(!strstr(out, "Reloading active modules"));
		free(out);
		free(err);
		raw = test_read_alloc(reload_log, NULL);
		CHECK(*raw == '\0');
		free(raw);

		/* Activate only panel and dock-background */
		test_write_text(p_pend, "");
		test_write_text(p_bg, "");
		CHECK(run_switch_captured(root, fake_self, cfg, data, home,
		                          path_env, NULL, NULL, 5, a, &out,
		                          &err) == 0);
		CHECK(strstr(out, "[5/5] Reloading active modules...") !=
		      NULL);
		CHECK(strstr(out, "(reloaded)") != NULL);
		free(out);
		free(err);
		raw = test_read_alloc(reload_log, NULL);
		CHECK(!strcmp(raw, "panel off\n"
		                   "dock background off\n"
		                   "panel on\n"
		                   "dock background on\n"));
		free(raw);
		test_rmtree(tmp_state);
		free(tmp_state);
		free(p_pend);
		free(p_bg);
	}

	free(root);
	free(data);
	free(cfg);
	free(home);
	free(calls_log);
	free(reload_log);
	free(bdir);
	free(kde);
	free(fake_self);
}

static void
test_curl_breeze_and_librsvg_hint(const char *tmp)
{
	char *root, *data, *cfg, *home, *pkg, *tar_dir, *bin_dir, *path_env;
	char *calls_log, *out, *err, *p, *body;

	root = pathf("%s/droot", tmp);
	data = pathf("%s/ddata", tmp);
	cfg = pathf("%s/dcfg", tmp);
	home = pathf("%s/dhome", tmp);
	pkg = pathf("%s/dpkg", tmp);
	tar_dir = pathf("%s/dtar", tmp);
	bin_dir = pathf("%s/dbin", tmp);
	calls_log = pathf("%s/dcalls.log", tmp);
	mkdir_p(tar_dir);
	mkdir_p(home);

	p = pathf("%s/build", root);
	write_mock_exporters(p, calls_log);
	free(p);
	test_write_textf(root, "config/panel.json", "{}\n");
	test_write_textf(cfg, "panel.json", "{}\n");
	test_write_textf(root, "themes/oxygen.tsv",
	                 "place\tfolder\tplaces/folder\tnote\n");

	test_write_textf(pkg,
	                 "libplasma-v6.8.4/src/desktoptheme/breeze/widgets/"
	                 "panel-background.svg",
	                 "<svg/>");
	test_write_textf(pkg,
	                 "libplasma-v6.8.4/src/desktoptheme/breeze/colors",
	                 "[Colors:Window]\nBackgroundNormal=239,240,241\n");
	test_write_textf(
		pkg, "libplasma-v6.8.4/src/desktoptheme/breeze-dark/colors",
		"[Colors:Window]\nBackgroundNormal=32,35,38\n"
		"ForegroundNormal=252,252,252\n");
	test_write_textf(pkg, "breeze-v6.8.4/colors/BreezeDark.colors",
	                 "[Colors:Window]\nBackgroundNormal=32,35,38\n"
	                 "ForegroundNormal=252,252,252\n");
	test_write_textf(pkg, "breeze-icons-v6.32.0/icons/breeze.theme.in",
	                 "[Icon Theme]\nName=Breeze\n");
	test_write_textf(pkg,
	                 "breeze-icons-v6.32.0/icons/breeze-dark.theme.in",
	                 "[Icon Theme]\nName=Breeze Dark\n");
	test_write_textf(pkg,
	                 "breeze-icons-v6.32.0/icons/commonthemeinfo.theme.in",
	                 "Directories=22x22/status\n");
	test_write_textf(
		pkg, "breeze-icons-v6.32.0/icons-dark/22x22/status/test.svg",
		"<svg/>");

	{
		char *t1[7] = { "tar", "-czf", NULL,
		                "-C",  pkg,    "libplasma-v6.8.4",
		                NULL };
		char *t2[7] = { "tar", "-czf",          NULL, "-C",
		                pkg,   "breeze-v6.8.4", NULL };
		char *t3[7] = { "tar", "-czf", NULL,
		                "-C",  pkg,    "breeze-icons-v6.32.0",
		                NULL };

		t1[2] = pathf("%s/libplasma.tar.gz", tar_dir);
		t2[2] = pathf("%s/breeze.tar.gz", tar_dir);
		t3[2] = pathf("%s/breeze-icons.tar.gz", tar_dir);
		CHECK(run_cmd_logged(t1, NULL, NULL, 1) == 0);
		CHECK(run_cmd_logged(t2, NULL, NULL, 1) == 0);
		CHECK(run_cmd_logged(t3, NULL, NULL, 1) == 0);
		free(t1[2]);
		free(t2[2]);
		free(t3[2]);
	}

	p = pathf("%s/curl", bin_dir);
	body = pathf(
		"#!/bin/sh\n"
		"out=\"\"; url=\"\"\n"
		"while [ \"$#\" -gt 0 ]; do\n"
		"  case \"$1\" in\n"
		"    -o) out=\"$2\"; shift 2 ;;\n"
		"    http://*|https://*) url=\"$1\"; shift ;;\n"
		"    *) shift ;;\n"
		"  esac\n"
		"done\n"
		"case \"$url\" in\n"
		"  *libplasma-v6.8.4*) cp '%s/libplasma.tar.gz' \"$out\" ;;\n"
		"  *breeze-icons-v6.32.0*) "
		"cp '%s/breeze-icons.tar.gz' \"$out\" ;;\n"
		"  *breeze-v6.8.4*) cp '%s/breeze.tar.gz' \"$out\" ;;\n"
		"  *) echo \"bad url: $url\" >&2; exit 1 ;;\n"
		"esac\n",
		tar_dir, tar_dir, tar_dir);
	test_write_exec(p, body);
	free(p);
	free(body);

	path_env = pathf("%s:%s", bin_dir,
	                 getenv("PATH") ? getenv("PATH") : "/usr/bin");

	{
		char *a[2] = { "breeze-dark", "--no-reload" };

		CHECK(run_switch_captured(root, "mak4", cfg, data, home,
		                          path_env, NULL, NULL, 2, a, &out,
		                          &err) == 0);
		CHECK(strstr(out, "Downloading libplasma v6.8.4") != NULL);
		CHECK(strstr(out, "Downloading breeze v6.8.4") != NULL);
		CHECK(strstr(out, "Downloading breeze-icons v6.32.0") != NULL);
		CHECK(test_is_filef(data,
		                    "kde/color-schemes/BreezeDark.colors"));
		CHECK(test_is_filef(data,
		                    "kde/icons/breeze-dark/index.theme"));
		free(out);
		free(err);
	}

	/* Poison curl; --rebuild must NOT re-download breeze without lnf */
	p = pathf("%s/curl", bin_dir);
	test_write_exec(p, "#!/bin/sh\necho POISON_CURL >&2\nexit 99\n");
	free(p);
	{
		char *a[3] = { "breeze-dark", "--rebuild", "--no-reload" };

		CHECK(run_switch_captured(root, "mak4", cfg, data, home,
		                          path_env, NULL, NULL, 3, a, &out,
		                          &err) == 0);
		CHECK(strstr(out, "Loading breeze-dark sources from ") !=
		      NULL);
		CHECK(!strstr(out, "Downloading "));
		CHECK(!strstr(err, "POISON_CURL"));
		free(out);
		free(err);
	}

	/* Missing librsvg error surfaces Homebrew install hint & cleans stage
	 */
	p = pathf("%s/build/panel-export", root);
	test_write_exec(p,
	                "#!/bin/sh\n"
	                "echo 'dyld: Library not loaded: librsvg-2.2.dylib' "
	                ">&2\n"
	                "exit 1\n");
	free(p);
	{
		char *a[3] = { "breeze-dark", "--rebuild", "--no-reload" };

		CHECK(run_switch_captured(root, "mak4", cfg, data, home,
		                          path_env, NULL, NULL, 3, a, &out,
		                          &err) == 1);
		CHECK(strstr(err, "Install librsvg via Homebrew") != NULL);
		free(out);
		free(err);
	}

	free(path_env);
	free(root);
	free(data);
	free(cfg);
	free(home);
	free(pkg);
	free(tar_dir);
	free(bin_dir);
	free(calls_log);
}

int
main(void)
{
	char tmp[PATH_MAX];

	test_mkdtemp(tmp, sizeof(tmp), "mak4-theme-c-test");
	test_accent_and_tarballs();
	test_status_list_and_bundled(tmp);
	test_export_cache_and_reload(tmp);
	test_curl_breeze_and_librsvg_hint(tmp);
	test_rmtree(tmp);
	puts("PASS: theme-switch presets, accent, cache, KDE v6.8.4/v6.32.0 "
	     "fetch, exporters and selective reload");
	return 0;
}
