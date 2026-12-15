/* Offline unit tests for src/theme-switch.c. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include "../src/theme-switch.c"
#include "helpers.h"

char *argv0 = "theme-switch-c-test";

struct test_env {
	char *root, *data, *cfg, *home, *bin, *pkg, *tar, *tmpdir, *path;
	char *calls_log, *curl_log, *reload_log, *self;
};

struct kv_file {
	const char *rel, *text;
};

static int
has_all_v(const char *hay, va_list ap)
{
	const char *needle;
	int ok = hay != NULL;

	while ((needle = va_arg(ap, const char *)))
		ok = ok && strstr(hay, needle) != NULL;
	return ok;
}

static int
has_all(const char *hay, ...)
{
	va_list ap;
	int ok;

	va_start(ap, hay);
	ok = has_all_v(hay, ap);
	va_end(ap);
	return ok;
}

static char *
read_rel(const char *dir, const char *rel)
{
	char *p = rel ? pathf("%s/%s", dir, rel) : copy_string(dir);
	char *raw = test_read_alloc(p, NULL);

	free(p);
	return raw;
}

static int
file_has(const char *dir, const char *rel, ...)
{
	char *raw = read_rel(dir, rel);
	va_list ap;
	int ok;

	va_start(ap, rel);
	ok = has_all_v(raw, ap);
	va_end(ap);
	free(raw);
	return ok;
}

static int
file_eq(const char *path, const char *want)
{
	char *raw = test_read_alloc(path, NULL);
	int ok = !strcmp(raw, want);

	free(raw);
	return ok;
}

static void
write_files(const char *dir, const struct kv_file *files, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		test_write_textf(dir, files[i].rel, files[i].text);
}

static int
run_switch_captured(const struct test_env *e, const char *extra_key,
                    const char *extra_val, int argc, char **argv, char **out,
                    char **err)
{
	int p_out[2] = { -1, -1 }, p_err[2] = { -1, -1 };
	pid_t pid;

	free(*out);
	free(*err);
	*out = NULL;
	*err = NULL;
	CHECK(pipe(p_out) == 0 && pipe(p_err) == 0);
	fflush(NULL);
	pid = fork();
	CHECK(pid >= 0);
	if (!pid) {
		static const char *const unset_vars[] = {
			"XDG_DATA_HOME",   "XDG_CONFIG_HOME",
			"MKD_VENDOR_DIR", "MKD_THEME_NO_RELOAD",
			"MKD_VERBOSE",    "MKD_LOOK_AND_FEEL",
			"MKD_THEME",      "MKD_COLOR_SCHEME",
			"MKD_ICON_THEME", "MKD_KDE_STORE_URL",
			"MKD_NO_PROFILE",
		};
		size_t i;
		int rc;

		close(p_out[0]);
		close(p_err[0]);
		CHECK(dup2(p_out[1], STDOUT_FILENO) >= 0);
		CHECK(dup2(p_err[1], STDERR_FILENO) >= 0);
		close(p_out[1]);
		close(p_err[1]);
		CHECK(setenv("HOME", e->home, 1) == 0);
		CHECK(setenv("TMPDIR", e->tmpdir, 1) == 0);
		CHECK(setenv("MKD_TEST_NO_MACH", "1", 1) == 0);
		CHECK(setenv("PATH", e->path, 1) == 0);
		CHECK(setenv("MKD_DATA_DIR", e->data, 1) == 0);
		CHECK(setenv("MKD_CONFIG_DIR", e->cfg, 1) == 0);
		for (i = 0; i < LEN(unset_vars); i++)
			unsetenv(unset_vars[i]);
		if (extra_key && extra_val)
			CHECK(setenv(extra_key, extra_val, 1) == 0);
		rc = mkd_theme_switch(e->root, e->self, e->cfg, argc, argv);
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
run_sw(const struct test_env *e, const char *ek, const char *ev, char **out,
       char **err, ...)
{
	char *argv[16], *arg;
	int argc = 0;
	va_list ap;

	va_start(ap, err);
	while (argc < 16 && (arg = va_arg(ap, char *)))
		argv[argc++] = arg;
	va_end(ap);
	CHECK(argc < 16);
	return run_switch_captured(e, ek, ev, argc, argv, out, err);
}

static double
jnum(CFTypeRef obj, const char *key)
{
	CFTypeRef v = json_get(obj, key);
	double d = -1.0;

	if (v && CFGetTypeID(v) == CFNumberGetTypeID())
		CFNumberGetValue((CFNumberRef)v, kCFNumberDoubleType, &d);
	return d;
}

static int
jbool(CFTypeRef obj, const char *key)
{
	CFTypeRef v = json_get(obj, key);

	return v && CFGetTypeID(v) == CFBooleanGetTypeID() &&
	       CFBooleanGetValue((CFBooleanRef)v);
}

static int
near_rgb_json(CFTypeRef obj, const char *key, int r, int g, int b)
{
	double c[3], want[3];
	int i;

	if (!copy_json_color(obj, key, c))
		return 0;
	want[0] = (double)r / 255.0;
	want[1] = (double)g / 255.0;
	want[2] = (double)b / 255.0;
	for (i = 0; i < 3; i++)
		if (c[i] - want[i] <= -0.003 || c[i] - want[i] >= 0.003)
			return 0;
	return 1;
}

static int
list_line_has(const char *out, const char *prefix, const char *item)
{
	const char *p = strstr(out, prefix);
	const char *start, *end;
	size_t ilen = strlen(item);

	if (!p || (p != out && p[-1] != '\n'))
		return 0;
	start = p + strlen(prefix);
	end = strchr(start, '\n');
	if (!end)
		end = start + strlen(start);
	for (p = start;;) {
		const char *hit = strstr(p, item);

		if (!hit || hit + ilen > end)
			return 0;
		if ((hit == start ||
		     (hit >= start + 2 && hit[-2] == ',' && hit[-1] == ' ')) &&
		    (hit + ilen == end || hit[ilen] == ','))
			return 1;
		p = hit + 1;
	}
}

static void
write_mock_exporters(const char *build_dir, const char *calls_log)
{
	static const char *const tools[5][2] = {
		{ "panel-export", "write(arg[#arg] .. '/pieces.tsv', "
		                  "'frame\\tsouth\\t0\\n')\n" },
		{ "tasks-export", "write(arg[#arg] .. '/pieces.tsv', "
		                  "'frame\\tnormal\\t0\\n')\n" },
		{ "buttons-export",
		  "write(arg[1] .. '/close_active@2x.png', 'PNG')\n" },
		{ "aurorae-export",
		  "write(arg[#arg] .. '/close_active@2x.png', 'PNG')\n" },
		{ "icon-export",
		  "if arg[1] == 'tray' then\n"
		  "  write(arg[#arg] .. '/colors', 'text=17,34,51\\n')\n"
		  "else\n"
		  "  write(arg[#arg] .. '/places/folder/256.png', 'PNG')\n"
		  "end\n" },
	};
	char *p, *body;
	size_t i;

	for (i = 0; i < LEN(tools); i++) {
		p = pathf("%s/%s", build_dir, tools[i][0]);
		body = pathf(
			"#!/usr/bin/env luajit\n"
			"local ffi = require('ffi')\n"
			"ffi.cdef[[int mkdir(const char *, unsigned "
			"short);]]\n"
			"local function mkdir_p(d)\n"
			"  local cur = ''\n"
			"  for s in d:gmatch('[^/]+') do\n"
			"    cur = cur .. '/' .. s; ffi.C.mkdir(cur, 493)\n"
			"  end\n"
			"end\n"
			"local function write(p, s)\n"
			"  mkdir_p(p:match('^(.*)/'))\n"
			"  local f = assert(io.open(p, 'wb'))\n"
			"  f:write(s); f:close()\n"
			"end\n"
			"local lf = assert(io.open('%s', 'ab'))\n"
			"lf:write('%s' .. (#arg > 0 and (' ' .. "
			"table.concat(arg, ' ')) or '') .. '\\n')\n"
			"lf:close()\n%s",
			calls_log, tools[i][0], tools[i][1]);
		test_write_exec(p, body);
		free(p);
		free(body);
	}
}

static void
write_poison(const char *bin, const char *name)
{
	char *p = pathf("%s/%s", bin, name);
	char *body = pathf("#!/usr/bin/env luajit\n"
	                   "io.stderr:write('POISON_%s\\n')\nos.exit(99)\n",
	                   name);

	test_write_exec(p, body);
	free(p);
	free(body);
}

struct mock_http_rule {
	const char *match;
	const char *file_path;
	const char *body;
};
static const char *mock_http_log_path;
static struct mock_http_rule mock_http_rules[8];
static size_t mock_http_nrules;
static int mock_http_poison;

static int
mock_http_fetch(const char *url, const char *out_path, char **out_buf)
{
	size_t i;

	if (mock_http_log_path) {
		FILE *lf = fopen(mock_http_log_path, "ab");
		if (lf) {
			fprintf(lf, "%s\n", url);
			fclose(lf);
		}
	}
	if (mock_http_poison) {
		fprintf(stderr, "POISON_HTTP: %s\n", url);
		return -1;
	}
	for (i = 0; i < mock_http_nrules; i++) {
		if (!strstr(url, mock_http_rules[i].match))
			continue;
		if (out_path && mock_http_rules[i].file_path) {
			size_t sz = 0;
			char *raw = test_read_alloc(
				mock_http_rules[i].file_path, &sz);
			int rc;
			if (!raw)
				return -1;
			rc = mkd_write_atomic(out_path, raw, sz, 0644);
			free(raw);
			return rc < 0 ? -1 : 0;
		}
		if (out_buf && mock_http_rules[i].body) {
			*out_buf = copy_string(mock_http_rules[i].body);
			return 0;
		}
	}
	fprintf(stderr, "bad url: %s\n", url);
	return -1;
}

static void
mock_http_reset(const char *log_path, int poison)
{
	mock_http_log_path = log_path;
	mock_http_nrules = 0;
	mock_http_poison = poison;
	theme_http_hook = mock_http_fetch;
}

static void
mock_http_add(const char *match, const char *file_path, const char *body)
{
	CHECK(mock_http_nrules < LEN(mock_http_rules));
	mock_http_rules[mock_http_nrules].match = match;
	mock_http_rules[mock_http_nrules].file_path = file_path;
	mock_http_rules[mock_http_nrules].body = body;
	mock_http_nrules++;
}

static void
make_tar(const char *tar_dir, const char *tar_name, const char *pkg_dir,
         const char *item)
{
	char *out = pathf("%s/%s", tar_dir, tar_name);
	char *argv[7] = { "tar",           "-czf",       out, "-C",
	                  (char *)pkg_dir, (char *)item, NULL };

	CHECK(run_cmd_logged(argv, NULL, NULL, 1) == 0);
	free(out);
}

static void
make_store_pkg(const struct test_env *e, const char *name, const char *bg,
               const char *fg, const char *sbg, const char *sfg)
{
	char rel[PATH_MAX], bundle[128], tar_name[128];
	char *pcol = pathf("[Colors:Window]\nBackgroundNormal=%s\n"
	                   "ForegroundNormal=%s\n",
	                   bg, fg);
	char *scol = pathf("%s[Colors:Selection]\nBackgroundNormal=%s\n"
	                   "ForegroundNormal=%s\n",
	                   pcol, sbg, sfg);

	snprintf(bundle, sizeof(bundle), "%s-bundle", name);
	snprintf(rel, sizeof(rel), "%s/%s/widgets/panel-background.svg",
	         bundle, name);
	test_write_textf(e->pkg, rel, "<svg/>");
	snprintf(rel, sizeof(rel), "%s/%s/colors", bundle, name);
	test_write_textf(e->pkg, rel, pcol);
	snprintf(rel, sizeof(rel), "%s/%s.colors", bundle, name);
	test_write_textf(e->pkg, rel, scol);
	snprintf(tar_name, sizeof(tar_name), "%s.tar.gz", name);
	make_tar(e->tar, tar_name, e->pkg, bundle);
	free(pcol);
	free(scol);
}

static void
env_init(struct test_env *e, const char *tmp, const char *tag,
         int with_exporters)
{
	char *bdir;

	memset(e, 0, sizeof(*e));
	e->root = pathf("%s/%s/root", tmp, tag);
	e->data = pathf("%s/%s/data", tmp, tag);
	e->cfg = pathf("%s/%s/cfg", tmp, tag);
	e->home = pathf("%s/%s/home", tmp, tag);
	e->bin = pathf("%s/%s/bin", tmp, tag);
	e->pkg = pathf("%s/%s/pkg", tmp, tag);
	e->tar = pathf("%s/%s/tar", tmp, tag);
	e->tmpdir = pathf("%s/%s/tmpdir", tmp, tag);
	e->calls_log = pathf("%s/%s/calls.log", tmp, tag);
	e->curl_log = pathf("%s/%s/curl.log", tmp, tag);
	e->reload_log = pathf("%s/%s/reload.log", tmp, tag);
	e->self = copy_string("mkd");
	e->path = pathf("%s:%s", e->bin,
	                getenv("PATH") ? getenv("PATH") : "/usr/bin");
	mkdir_p(e->data);
	mkdir_p(e->home);
	mkdir_p(e->bin);
	mock_http_reset(NULL, 1);
	mkdir_p(e->tar);
	mkdir_p(e->tmpdir);
	if (with_exporters) {
		bdir = pathf("%s/build", e->root);
		write_mock_exporters(bdir, e->calls_log);
		free(bdir);
		test_write_textf(e->root, "config/panel.json", "{}\n");
		test_write_textf(e->root, "config/icons.tsv",
		                 "place\tfolder\tplaces/folder\tnote\n");
	}
}

static void
env_free(struct test_env *e)
{
	free(e->root);
	free(e->data);
	free(e->cfg);
	free(e->home);
	free(e->bin);
	free(e->pkg);
	free(e->tar);
	free(e->tmpdir);
	free(e->path);
	free(e->calls_log);
	free(e->curl_log);
	free(e->reload_log);
	free(e->self);
}

static void
test_accent_and_tarballs(void)
{
	static const char *const tars[5][2] = {
		{ "libplasma", "v6.8.4" },     { "breeze", "v6.8.4" },
		{ "oxygen", "v6.8.4" },        { "breeze-icons", "v6.32.0" },
		{ "oxygen-icons", "v6.32.0" },
	};
	int has = 0, rgb[3] = { 0 };
	char hex[8] = "";
	const struct kde_source *s;
	size_t i;

	CHECK(parse_accent_spec("#3DAEE9", &has, hex, rgb) == 0 && has == 1);
	CHECK(!strcmp(hex, "#3daee9"));
	CHECK(rgb[0] == 61 && rgb[1] == 174 && rgb[2] == 233);
	CHECK(parse_accent_spec(" 61 , 174 , 233 ", &has, hex, rgb) == 0 &&
	      has == 1 && !strcmp(hex, "#3daee9"));
	CHECK(parse_accent_spec("none", &has, hex, rgb) == 0 && has == 0 &&
	      hex[0] == '\0');
	CHECK(parse_accent_spec("#12345z", &has, hex, rgb) < 0);
	CHECK(parse_accent_spec("256,0,0", &has, hex, rgb) < 0);
	CHECK(!strcmp(CACHE_TAG, "v6.8.4-16b"));
	for (i = 0; i < LEN(tars); i++) {
		s = find_tarball(tars[i][0]);
		CHECK(s && !strcmp(s->ver, tars[i][1]) &&
		      strstr(s->url, tars[i][1]));
	}
}

static void
test_status_list_and_vendor(const char *tmp)
{
	static const struct kv_file root_files[] = {
		{ "config/panel.json",
		  "{\"background\":[0.16,0.18,0.2],\"text\":[0.9,0.9,0.9],"
		  "\"selection\":[0.22,0.4,0.6],\"selectionText\":[0.9,0.9,"
		  "0.9],\"thickness\":48}\n" },
		{ "config/menubar.json", "{\"thickness\":24}\n" },
	};
	static const struct kv_file vendor_files[] = {
		{ "vendor/oxygen/lookandfeel/org.kde.oxygen/contents/defaults",
		  "[plasmarc][Theme]\nname=oxygen\n"
		  "[kdeglobals][General]\nColorScheme=OxygenDark\n"
		  "[kdeglobals][Icons]\nTheme=oxygen\n" },
		{ "vendor/oxygen/desktoptheme/oxygen/widgets/"
		  "panel-background.svg",
		  "<svg/>" },
		{ "vendor/oxygen/desktoptheme/oxygen/colors",
		  "[Colors:Window]\nBackgroundNormal=41,46,51\n"
		  "ForegroundNormal=230,231,232\n" },
		{ "vendor/oxygen/color-schemes/Oxygen.colors",
		  "[Colors:Window]\nBackgroundNormal=214,210,208\n"
		  "ForegroundNormal=34,31,30\n" },
		{ "vendor/oxygen/color-schemes/OxygenDark.colors",
		  "[Colors:Window]\nBackgroundNormal=41,46,51\n"
		  "ForegroundNormal=230,231,232\n"
		  "[Colors:Selection]\nBackgroundNormal=56,102,153\n"
		  "ForegroundNormal=255,255,255\n" },
		{ "vendor/oxygen-icons/index.theme",
		  "[Icon Theme]\nName=Oxygen\n" },
		{ "vendor/libplasma/src/desktoptheme/breeze/widgets/"
		  "panel-background.svg",
		  "<svg/>" },
		{ "vendor/libplasma/src/desktoptheme/breeze/plasmarc",
		  "[BlurBehindEffect]\nenabled=true\n" },
	};
	static const struct kv_file kde_files[] = {
		{ "kde/plasma/look-and-feel/org.example.custom/contents/"
		  "defaults",
		  "[plasmarc][Theme]\nname=custom-plasma\n" },
		{ "kde/color-schemes/CustomScheme.colors",
		  "[Colors:Window]\nBackgroundNormal=4,5,6\n" },
		{ "kde/icons/custom-icons/index.theme",
		  "[Icon Theme]\nName=Custom Icons\n" },
		{ "kde/aurorae/themes/custom-deco/close.svg", "<svg/>" },
	};
	static const char *const bad_opts[][2] = {
		{ "--root", "/tmp" },        { "--data-dir", "/tmp" },
		{ "--root=/tmp", NULL },     { "--data-dir=/tmp", NULL },
		{ "--search", NULL },        { "--search", "nordic" },
		{ "--search=nordic", NULL }, { "--folder", NULL },
		{ "--folder", "restore" },   { "--folder=foo", NULL },
	};
	struct test_env e;
	char *out = NULL, *err = NULL, *out2 = NULL, *err2 = NULL;
	size_t i;

	env_init(&e, tmp, "s", 1);
	write_poison(e.bin, "make");
	mock_http_reset(NULL, 1);
	write_files(e.root, root_files, LEN(root_files));
	test_write_textf(
		e.cfg, "config.json",
		"{\"panel\":{\"background\":[0.9,0.9,0.9],\"text\":[0.1,0.1,0."
		"1],"
		"\"selection\":[0.2,0.4,0.8],\"selectionText\":[1,1,1],"
		"\"thickness\":52,\"floating\":true}}\n");

	/* Help */
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-h", NULL) == 0);
	CHECK(has_all(out, "-a COLOR", "-r", "-i [1|0|-s]", NULL));
	CHECK(!strstr(out, "--folder") && !strstr(out, "BACKUP_DIR") &&
	      !strstr(out, "--search") && !*err);

	/* Default status matches explicit -s; verbose matches MKD_VERBOSE */
	CHECK(run_sw(&e, NULL, NULL, &out, &err, NULL) == 0);
	CHECK(run_sw(&e, NULL, NULL, &out2, &err2, "-s", NULL) == 0);
	CHECK(!strcmp(out, out2) && strstr(out, "(not installed)") &&
	      !strstr(out, "(bundled)") && !strstr(out, "  panel:") &&
	      !strstr(out, "Config:"));

	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-s", "-v", NULL) == 0);
	CHECK(has_all(out, "  panel: ", "(missing)",
	              "Config: ", "  selectionText: ", NULL));
	CHECK(!strstr(out, "(bundled)"));
	CHECK(run_sw(&e, "MKD_VERBOSE", "1", &out2, &err2, NULL) == 0);
	CHECK(!strcmp(out2, out));

	/* Custom themes discovered across KDE search directories */
	write_files(e.data, kde_files, LEN(kde_files));
	test_write_textf(e.home,
	                 ".local/share/plasma/desktoptheme/custom-plasma/"
	                 "colors",
	                 "[Colors:Window]\nBackgroundNormal=1,2,3\n");
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-l", NULL) == 0);
	CHECK(strstr(out, "Default: oxygen\n") != NULL &&
	      !strstr(out, "(bundled)"));
	CHECK(!strstr(out, "Presets:") && !strstr(out, "(none)") && !*err);
	CHECK(list_line_has(out, "Look-and-Feel: ", "org.example.custom"));
	CHECK(list_line_has(out, "Desktop themes: ", "custom-plasma"));
	CHECK(list_line_has(out, "Color schemes: ", "CustomScheme"));
	CHECK(list_line_has(out, "Icon themes: ", "custom-icons"));
	CHECK(list_line_has(out, "Aurorae decorations: ", "custom-deco"));

	/* Local vendor lookup exports oxygen offline without curl/make */
	write_files(e.root, vendor_files, LEN(vendor_files));
	test_write_text(e.calls_log, "");
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "oxygen", "-n", NULL) == 0);
	CHECK(has_all(out, "Loading oxygen sources from ",
	              "[1/5] Exporting panel frames...", "Theme: oxygen",
	              NULL));
	CHECK(!strstr(out, "Downloading ") && !strstr(out, "(bundled)") &&
	      !strstr(err, "POISON_"));
	CHECK(test_is_filef(e.data, "assets/panel/pieces.tsv") &&
	      test_is_filef(e.data, "assets/dock/pieces.tsv") &&
	      test_is_filef(e.data, "assets/tasks/pieces.tsv") &&
	      test_is_filef(e.data, "assets/buttons/close_active@2x.png") &&
	      test_is_filef(e.data, "assets/tray/colors") &&
	      test_is_filef(e.data, "assets/icons/places/folder/256.png"));
	CHECK(file_has(e.cfg, "themes/oxygen.json", "\"name\": \"oxygen\"",
	               "\"lookAndFeel\": \"org.kde.oxygen\"",
	               "\"plasmaTheme\": \"oxygen\"",
	               "\"colorScheme\": \"OxygenDark\"",
	               "\"iconTheme\": \"oxygen\"", NULL));
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-l", NULL) == 0 &&
	      list_line_has(out, "Configured themes: ", "oxygen"));

	/* Status reports installed once all 6 roles exist; second switch hits
	 * cache without running exporters or curl. */
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-s", NULL) == 0);
	CHECK(strstr(out, "(installed)") != NULL && !strstr(out, "(bundled)"));
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-sv", NULL) == 0);
	CHECK(strstr(out, "  panel: ") != NULL &&
	      strstr(out, "(installed)") != NULL && !strstr(out, "(missing)"));
	test_write_text(e.calls_log, "");
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "oxygen", "-n", NULL) == 0);
	CHECK(strstr(out, "Loading theme oxygen from ") != NULL &&
	      !strstr(out, "[1/5]") && file_eq(e.calls_log, ""));

	/* Default config dir falls back to ~/.config/makde when unset. */
	{
		pid_t pid;
		char *cfg_pj = pathf("%s/.config/makde/config.json", e.home);

		fflush(NULL);
		pid = fork();
		CHECK(pid >= 0);
		if (!pid) {
			int fd = open("/dev/null", O_WRONLY);
			if (fd >= 0) {
				dup2(fd, STDOUT_FILENO);
				dup2(fd, STDERR_FILENO);
				close(fd);
			}
			unsetenv("MKD_CONFIG_DIR");
			unsetenv("XDG_CONFIG_HOME");
			unsetenv("MKD_MENU_CONFIG");
			unsetenv("MKD_VENDOR_DIR");
			CHECK(setenv("HOME", e.home, 1) == 0);
			CHECK(setenv("MKD_DATA_DIR", e.data, 1) == 0);
			CHECK(setenv("TMPDIR", e.tmpdir, 1) == 0);
			CHECK(setenv("PATH", e.path, 1) == 0);
			_exit(mkd_theme_switch(e.root, e.self, NULL, 2,
			                       (char *[]){ "oxygen", "-n" }));
		}
		CHECK(test_wait_pid(pid) == 0);
		CHECK(test_is_file(cfg_pj));
		free(cfg_pj);
	}

	/* Invalid accent & removed options return exit code 2 */
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "oxygen", "-a", "badcolor",
	             NULL) == 2);
	CHECK(strstr(err, "invalid -a") != NULL);

	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-s", "oxygen", NULL) == 2 &&
	      strstr(err, "unexpected argument") != NULL);
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-l", "oxygen", NULL) == 2 &&
	      strstr(err, "unexpected argument") != NULL);
	for (i = 0; i < LEN(bad_opts); i++) {
		char *a[2] = { (char *)bad_opts[i][0],
		               (char *)bad_opts[i][1] };
		int ac = a[1] ? 2 : 1;

		CHECK(run_switch_captured(&e, NULL, NULL, ac, a, &out, &err) ==
		      2);
		CHECK(strstr(err, "unknown option") != NULL);
	}
	free(out);
	free(err);
	free(out2);
	free(err2);
	env_free(&e);
}

static void
check_reload(const struct test_env *e, const char *tmp_state, const char *ek,
             const char *ev, char **out, char **err, const char *want_log,
             const char *want_err, ...)
{
	va_list ap;
	const char *m;

	test_rmtree(tmp_state);
	test_write_text(e->reload_log, "");
	va_start(ap, want_err);
	while ((m = va_arg(ap, const char *)))
		test_write_textf(tmp_state, m, "");
	va_end(ap);
	CHECK(run_sw(e, ek, ev, out, err, "org.example.synth", "-a", "#3daee9",
	             "-d", "synth-deco", NULL) == (want_err ? 1 : 0));
	if (want_err)
		CHECK(strstr(*err, want_err) != NULL &&
		      !strstr(*err, "MISSING_NO_PROFILE"));
	else
		CHECK(*want_log ? has_all(*out,
		                          "[5/5] Reloading active modules...",
		                          "(reloaded)", NULL) :
		                  !strstr(*out, "Reloading active modules"));
	CHECK(file_eq(e->reload_log, want_log));
}

static int
run_synth(const struct test_env *e, char **out, char **err, const char *f1,
          const char *f2)
{
	return run_sw(e, NULL, NULL, out, err, "org.example.synth", "-a",
	              "#3daee9", "-d", "synth-deco", f1, f2, NULL);
}

static void
test_export_cache_and_reload(const char *tmp)
{
	static const struct kv_file synth_files[] = {
		{ "plasma/desktoptheme/breeze/colors",
		  "[Colors:Window]\nBackgroundNormal=239,240,241\n" },
		{ "plasma/desktoptheme/synth/widgets/panel-background.svg",
		  "<svg/>" },
		{ "plasma/desktoptheme/synth/colors",
		  "[Colors:Window]\nForegroundNormal=17,34,51\n"
		  "BackgroundNormal=204,221,238\n" },
		{ "plasma/look-and-feel/org.example.synth/contents/defaults",
		  "[plasmarc][Theme]\nname=synth\n"
		  "[kdeglobals][General]\nColorScheme=SynthColor\n"
		  "[kdeglobals][Icons]\nTheme=synth-icons\n" },
		{ "color-schemes/SynthColor.colors",
		  "[Colors:Window]\nForegroundNormal=17,34,51\n"
		  "BackgroundNormal=204,221,238\n"
		  "[Colors:Selection]\nBackgroundNormal=10,20,30\n"
		  "ForegroundNormal=240,245,250\n" },
		{ "icons/synth-icons/index.theme",
		  "[Icon Theme]\nName=Synth\n" },
		{ "aurorae/themes/synth-deco/close.svg", "<svg/>" },
	};
	struct test_env e;
	char *kde, *out = NULL, *err = NULL, *raw, *body, *tmp_state, fmt[64];
	CFTypeRef pj, mj;

	env_init(&e, tmp, "e", 1);
	free(e.self);
	e.self = pathf("%s/e/fake-mkd", tmp);
	kde = pathf("%s/kde", e.data);
	test_write_textf(
		e.cfg, "config.json",
		"{\"panel\":{\"background\":[0.9,0.9,0.9],\"text\":[0.1,0.1,"
		"0.1],\"selection\":[0.2,0.4,0.8],\"selectionText\":[1,1,1],"
		"\"thickness\":52,\"floating\":true,"
		"\"clock\":{\"format\":\"HH:mm\"}},"
		"\"menubar\":{\"thickness\":24,\"floating\":false}}\n");
	write_files(kde, synth_files, LEN(synth_files));
	free(kde);

	/* Full export with -a + -d */
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "org.example.synth", "-a",
	             "#3DAEE9", "-d", "synth-deco", "-n", NULL) == 0);
	CHECK(has_all(out, "[1/5] Exporting panel frames...",
	              "[2/5] Exporting task frames...",
	              "[3/5] Exporting window buttons...",
	              "[4/5] Exporting tray and app icons...",
	              "[5/5] Applying theme...",
	              "Theme: org.example.synth (accent #3daee9)", NULL));

	raw = test_read_alloc(e.calls_log, NULL);
	CHECK(has_all(raw, "panel-export --data-dir ", "--scheme-colors ",
	              "--accent #3daee9", "tasks-export --data-dir ",
	              "aurorae-export --colors ", "icon-export tray --plasma ",
	              " --icons ", "icon-export icons --icons ", "--table ",
	              NULL));
	CHECK(!strstr(raw, "--frames") &&
	      !strstr(raw, "icon-export tray --root"));
	free(raw);

	/* Verify config.json panel & menubar colors + preserved keys */
	raw = read_rel(e.cfg, "config.json");
	pj = json_decode(raw);
	free(raw);
	CHECK(pj);
	mj = json_get(pj, "menubar");
	CHECK(near_rgb_json(json_get(pj, "panel"), "background", 204, 221,
	                    238));
	CHECK(near_rgb_json(json_get(pj, "panel"), "text", 17, 34, 51));
	CHECK(near_rgb_json(json_get(pj, "panel"), "selection", 61, 174, 233));
	CHECK(jnum(json_get(pj, "panel"), "thickness") == 52);
	CHECK(jbool(json_get(pj, "panel"), "floating") == 1);
	CHECK(jtext_buf(json_get(json_get(pj, "panel"), "clock"), "format",
	                fmt, sizeof(fmt)) &&
	      !strcmp(fmt, "HH:mm"));
	CHECK(mj && near_rgb_json(mj, "selection", 61, 174, 233));
	CHECK(jnum(mj, "thickness") == 24);
	jfree(pj);

	/* Cache hit skips exporters; -r bypasses cache */
	{
		char slug[128], meta_rel[256];

		sanitize_slug("org.example.synth", slug, sizeof(slug));
		snprintf(meta_rel, sizeof(meta_rel),
		         "cache/%s-3daee9-deco-synth-deco-%s/theme.meta", slug,
		         CACHE_TAG);
		CHECK(file_has(e.data, meta_rel, "version=v6.8.4-16b\n",
		               NULL));
	}
	test_write_text(e.calls_log, "");
	test_write_textf(e.data, "assets/panel/pieces.tsv", "stale");
	CHECK(run_synth(&e, &out, &err, "-n", NULL) == 0);
	CHECK(strstr(out, "Loading theme org.example.synth from ") != NULL &&
	      !strstr(out, "[1/5]"));
	CHECK(file_eq(e.calls_log, ""));

	CHECK(run_synth(&e, &out, &err, "-rn", NULL) == 0);
	CHECK(strstr(out, "[1/5] Exporting panel frames...") != NULL);
	CHECK(file_has(e.calls_log, NULL, "panel-export", NULL));

	/* Selective reload: nothing active -> skip; active -> reload only it
	 * with MKD_NO_PROFILE=1 so saved module profile is never mutated. */
	body = pathf("#!/usr/bin/env luajit\n"
	             "if os.getenv('MKD_NO_PROFILE') ~= '1' then\n"
	             "  io.stderr:write('MISSING_NO_PROFILE\\n')\n"
	             "  os.exit(98)\n"
	             "end\n"
	             "local f = assert(io.open('%s', 'ab'))\n"
	             "f:write(table.concat(arg, ' ') .. '\\n')\nf:close()\n"
	             "if os.getenv('MKD_FAIL_RELOAD_ON') == '1' and "
	             "arg[#arg] == '1' then\n"
	             "  io.stderr:write('FAIL_PHASE_1\\n')\n"
	             "  os.exit(1)\n"
	             "end\n",
	             e.reload_log);
	test_write_exec(e.self, body);
	free(body);
	tmp_state = pathf("%s/makde", e.tmpdir);
	check_reload(&e, tmp_state, NULL, NULL, &out, &err, "", NULL, NULL);
	check_reload(&e, tmp_state, NULL, NULL, &out, &err,
	             "-p 0 -d background 0 -p 1 -d background 1\n", NULL,
	             "panel/restore.pending", "on/dock-background", NULL);
	check_reload(&e, tmp_state, NULL, NULL, &out, &err,
	             "-m 0 -d background 0 -d finder-icon 0 "
	             "-d trash-icon 0 -f folder-previews 0 -b 0 "
	             "-m 1 -d background 1 -d finder-icon 1 "
	             "-d trash-icon 1 -f folder-previews 1 -b 1\n",
	             NULL, "on/menu-bar", "on/dock-background",
	             "on/dock-finder-icon", "on/dock-trash-icon",
	             "on/finder-folder-previews", "on/window-buttons", NULL);
	check_reload(&e, tmp_state, NULL, NULL, &out, &err, "-m 0 -m 1\n",
	             NULL, "menu-bar/restore.pending", NULL);
	check_reload(&e, tmp_state, NULL, NULL, &out, &err, "-p 0 -p 1\n",
	             NULL, "panel/restore.pending", "on/menu-bar", NULL);
	test_write_textf(e.cfg, "modules",
	                 "menu-bar\ndock/background\nwindow-buttons\n");
	check_reload(&e, tmp_state, "MKD_FAIL_RELOAD_ON", "1", &out, &err,
	             "-m 0 -d background 0 -b 0 -m 1 -d background 1 -b 1\n",
	             "reload active modules failed", "on/menu-bar",
	             "on/dock-background", "on/window-buttons", NULL);
	CHECK(file_has(e.cfg, "modules",
	               "menu-bar\ndock/background\nwindow-buttons\n", NULL) &&
	      getenv("MKD_NO_PROFILE") == NULL);

	/* Multi-word unquoted name, metadata.desktop, R,G,B,A, icon fallback
	 */
	{
		static const struct kv_file mw[] = {
			{ "kde/plasma/desktoptheme/sumac-glass/"
			  "metadata.desktop",
			  "[Desktop Entry]\n"
			  "Name=[beta] Sumac Night Molten Glass\n"
			  "X-KDE-PluginInfo-Name=sumac-glass\n" },
			{ "kde/plasma/desktoptheme/sumac-glass/widgets/"
			  "panel-background.svg",
			  "<svg/>" },
			{ "kde/plasma/desktoptheme/sumac-glass/colors",
			  "[Colors:Window]\nBackgroundNormal=18,22,28,240\n"
			  "ForegroundNormal=255,255,255,252\n"
			  "[Colors:Selection]\n"
			  "BackgroundNormal=200,80,40,220\n" },
			{ "kde/icons/breeze/index.theme",
			  "[Icon Theme]\nName=Breeze\n" },
		};

		write_files(e.data, mw, LEN(mw));
		CHECK(run_sw(&e, NULL, NULL, &out, &err, "-n", "--", "[beta]",
		             "Sumac", "Night", "Molten", "Glass", NULL) == 0);
		raw = read_rel(e.cfg, "config.json");
		pj = json_decode(raw);
		free(raw);
		CHECK(pj &&
		      near_rgb_json(json_get(pj, "panel"), "background", 18,
		                    22, 28) &&
		      near_rgb_json(json_get(pj, "panel"), "text", 255, 255,
		                    255) &&
		      near_rgb_json(json_get(pj, "panel"), "selection", 200,
		                    80, 40));
		jfree(pj);
		CHECK(file_has(e.cfg,
		               "themes/-beta--Sumac-Night-Molten-Glass.json",
		               "\"name\": \"[beta] Sumac Night Molten Glass\"",
		               "\"iconTheme\": \"breeze\"", NULL));

		/* Case/separator variants canonicalize and hit shared cache */
		test_write_text(e.calls_log, "");
		CHECK(run_sw(&e, NULL, NULL, &out, &err, "Sumac-Glass", "-n",
		             NULL) == 0);
		CHECK(strstr(out, "Loading theme sumac-glass from ") != NULL &&
		      !strstr(out, "[1/5]"));
		CHECK(file_eq(e.calls_log, ""));
		CHECK(file_has(e.cfg, "themes/sumac-glass.json",
		               "\"name\": \"sumac-glass\"",
		               "\"plasmaTheme\": \"sumac-glass\"", NULL));

		CHECK(run_sw(&e, NULL, NULL, &out, &err, "sumac glass", "-rn",
		             NULL) == 0);
		CHECK(strstr(out, "Loading sumac-glass sources from ") !=
		              NULL &&
		      strstr(out, "Theme: sumac-glass") != NULL);
		CHECK(file_has(e.cfg, "themes/sumac-glass.json",
		               "\"name\": \"sumac-glass\"",
		               "\"plasmaTheme\": \"sumac-glass\"", NULL));
	}
	test_rmtree(tmp_state);
	free(tmp_state);
	free(out);
	free(err);
	env_free(&e);
}

static void
test_curl_breeze_and_librsvg_hint(const char *tmp)
{
	static const struct kv_file pkg_files[] = {
		{ "libplasma-v6.8.4/src/desktoptheme/breeze/widgets/"
		  "panel-background.svg",
		  "<svg/>" },
		{ "libplasma-v6.8.4/src/desktoptheme/breeze/colors",
		  "[Colors:Window]\nBackgroundNormal=239,240,241\n" },
		{ "libplasma-v6.8.4/src/desktoptheme/breeze-dark/colors",
		  "[Colors:Window]\nBackgroundNormal=32,35,38\n"
		  "ForegroundNormal=252,252,252\n" },
		{ "breeze-v6.8.4/colors/BreezeDark.colors",
		  "[Colors:Window]\nBackgroundNormal=32,35,38\n"
		  "ForegroundNormal=252,252,252\n" },
		{ "breeze-icons-v6.32.0/icons/breeze.theme.in",
		  "[Icon Theme]\nName=Breeze\n" },
		{ "breeze-icons-v6.32.0/icons/breeze-dark.theme.in",
		  "[Icon Theme]\nName=Breeze Dark\n" },
		{ "breeze-icons-v6.32.0/icons/commonthemeinfo.theme.in",
		  "Directories=22x22/status\n" },
		{ "breeze-icons-v6.32.0/icons-dark/22x22/status/test.svg",
		  "<svg/>" },
	};
	struct test_env e;
	char *out = NULL, *err = NULL, *p;
	char *t_lp, *t_br, *t_bi;

	env_init(&e, tmp, "d", 1);
	test_write_textf(e.cfg, "config.json", "{\"panel\":{}}\n");
	write_files(e.pkg, pkg_files, LEN(pkg_files));
	make_tar(e.tar, "libplasma.tar.gz", e.pkg, "libplasma-v6.8.4");
	make_tar(e.tar, "breeze.tar.gz", e.pkg, "breeze-v6.8.4");
	make_tar(e.tar, "breeze-icons.tar.gz", e.pkg, "breeze-icons-v6.32.0");

	t_lp = pathf("%s/libplasma.tar.gz", e.tar);
	t_br = pathf("%s/breeze.tar.gz", e.tar);
	t_bi = pathf("%s/breeze-icons.tar.gz", e.tar);
	mock_http_reset(NULL, 0);
	mock_http_add("libplasma-v6.8.4", t_lp, NULL);
	mock_http_add("breeze-icons-v6.32.0", t_bi, NULL);
	mock_http_add("breeze-v6.8.4", t_br, NULL);

	CHECK(run_sw(&e, NULL, NULL, &out, &err, "breeze-dark", "-n", NULL) ==
	      0);
	CHECK(has_all(out, "Downloading libplasma v6.8.4 from invent.kde.org",
	              "Downloading breeze v6.8.4 from invent.kde.org",
	              "Downloading breeze-icons v6.32.0 from invent.kde.org",
	              NULL));
	CHECK(test_is_filef(e.data, "kde/color-schemes/BreezeDark.colors"));
	CHECK(test_is_filef(e.data, "kde/icons/breeze-dark/index.theme"));
	CHECK(file_has(e.cfg, "themes/breeze-dark.json",
	               "\"colorScheme\": \"BreezeDark\"",
	               "BreezeDark.colors\"", "\"iconTheme\": \"breeze-dark\"",
	               NULL));
	CHECK(file_has(e.calls_log, NULL, "BreezeDark.colors", "breeze-dark",
	               NULL));

	/* Poison HTTP; -r must NOT re-download breeze without lnf */
	mock_http_reset(NULL, 1);
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "breeze-dark", "-rn", NULL) ==
	      0);
	CHECK(strstr(out, "Loading breeze-dark sources from ") != NULL);
	CHECK(!strstr(out, "Downloading ") && !strstr(err, "POISON_"));

	/* Missing librsvg error surfaces Homebrew install hint */
	p = pathf("%s/build/panel-export", e.root);
	test_write_exec(p, "#!/usr/bin/env luajit\n"
	                   "io.stderr:write('dyld: Library not loaded: "
	                   "librsvg-2.2.dylib\\n')\n"
	                   "os.exit(1)\n");
	free(p);
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "breeze-dark", "-rn", NULL) ==
	      1);
	CHECK(strstr(err, "Install librsvg via Homebrew") != NULL);
	free(t_lp);
	free(t_br);
	free(t_bi);
	free(out);
	free(err);
	env_free(&e);
}

static void
test_kde_store_install(const char *tmp)
{
	static const char *const n1 =
		"{\"id\":\"1327093\",\"name\":\"Nordic\","
		"\"typename\":\"Plasma Styles\",\"version\":\"2.2.0\","
		"\"downloads\":\"9876\",\"downloadname1\":\"Nordic.tar.gz\","
		"\"downloadlink1\":"
		"\"https://store.example.test/files/Nordic.tar.gz\"}";
	static const char *const n2 =
		"{\"id\":\"1327094\",\"name\":\"Nordic-Darker\","
		"\"typename\":\"Global Themes\",\"version\":\"1.4.0\","
		"\"downloads\":\"1234\","
		"\"downloadname1\":\"Nordic-Darker.tar.gz\","
		"\"downloadlink1\":"
		"\"https://store.example.test/files/Nordic-Darker.tar.gz\"}";
	struct test_env e;
	char *out = NULL, *err = NULL, *raw;
	char *j_both, *j_n2, *t_n1, *t_n2;
	CFTypeRef pj;

	env_init(&e, tmp, "k", 1);
	test_write_textf(e.cfg, "config.json",
	                 "{\"panel\":{\"thickness\":44}}\n");
	test_write_textf(e.data, "kde/plasma/desktoptheme/breeze/colors",
	                 "[Colors:Window]\nBackgroundNormal=239,240,241\n");
	test_write_textf(e.data, "kde/icons/oxygen/index.theme",
	                 "[Icon Theme]\nName=Oxygen\n");
	make_store_pkg(&e, "Nordic", "46,52,64", "216,222,233", "136,192,208",
	               "46,52,64");
	make_store_pkg(&e, "Nordic-Darker", "30,34,42", "216,222,233",
	               "136,192,208", "30,34,42");

	j_both = pathf("{\"ocs\":{\"meta\":{\"status\":\"ok\","
	               "\"statuscode\":100},\"data\":[%s,%s]}}",
	               n1, n2);
	j_n2 = pathf("{\"ocs\":{\"meta\":{\"status\":\"ok\","
	             "\"statuscode\":100},\"data\":[%s]}}",
	             n2);
	t_n1 = pathf("%s/Nordic.tar.gz", e.tar);
	t_n2 = pathf("%s/Nordic-Darker.tar.gz", e.tar);
	mock_http_reset(e.curl_log, 0);
	mock_http_add("search=nord&", NULL, j_both);
	mock_http_add("search=nordic&", NULL, j_both);
	mock_http_add("search=darker&", NULL, j_n2);
	mock_http_add("search=missing&", NULL,
	              "{\"ocs\":{\"meta\":{\"status\":\"ok\"},\"data\":[]}}");
	mock_http_add("https://store.example.test/files/Nordic.tar.gz", t_n1,
	              NULL);
	mock_http_add("https://store.example.test/files/Nordic-Darker.tar.gz",
	              t_n2, NULL);

	/* Ambiguous query lists similar themes and skips download/export */
	test_write_text(e.curl_log, "");
	test_write_text(e.calls_log, "");
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "nord", "-n", NULL) == 1);
	CHECK(has_all(out, "No exact match for 'nord'; similar themes:\n",
	              "Nordic", "Plasma Styles", "2.2.0", "9876 downloads",
	              "Nordic-Darker", "Global Themes", "1.4.0",
	              "1234 downloads", NULL));
	CHECK(!*err);
	raw = test_read_alloc(e.curl_log, NULL);
	CHECK(strstr(raw, "search=nord&") != NULL &&
	      !strstr(raw, "https://store.example.test/files/"));
	free(raw);
	CHECK(file_eq(e.calls_log, ""));
	CHECK(test_absentf(e.data, "kde/plasma/desktoptheme/Nordic/colors") &&
	      test_absentf(e.data,
	                   "kde/plasma/desktoptheme/Nordic-Darker/colors"));

	/* Empty query fails with unknown theme */
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "missing", "-n", NULL) == 1);
	CHECK(strstr(err, "unknown theme: missing") != NULL);

	/* Exact match installs, exports, updates config.json and theme def */
	test_write_text(e.curl_log, "");
	test_write_text(e.calls_log, "");
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "nordic", "-n", NULL) == 0);
	CHECK(has_all(out, "Downloading Nordic from KDE Store...",
	              "[1/5] Exporting panel frames...",
	              "[2/5] Exporting task frames...",
	              "[3/5] Exporting window buttons...",
	              "[4/5] Exporting tray and app icons...",
	              "[5/5] Applying theme...", "Theme: nordic", NULL));
	CHECK(!*err);

	raw = test_read_alloc(e.curl_log, NULL);
	CHECK(has_all(raw,
	              "https://api.kde-look.org/ocs/v1/content/data?"
	              "categories=722x104x112&search=nordic",
	              "https://store.example.test/files/Nordic.tar.gz", NULL));
	CHECK(!strstr(raw, "Nordic-Darker.tar.gz"));
	free(raw);
	CHECK(test_is_filef(e.data, "kde/plasma/desktoptheme/Nordic/widgets/"
	                            "panel-background.svg"));
	CHECK(test_is_filef(e.data, "kde/plasma/desktoptheme/Nordic/colors"));
	CHECK(test_is_filef(e.data, "kde/color-schemes/Nordic.colors"));

	raw = test_read_alloc(e.calls_log, NULL);
	CHECK(has_all(raw, "panel-export --data-dir ",
	              "tasks-export --data-dir ", "buttons-export ",
	              "icon-export tray ", "icon-export icons ", NULL));
	CHECK(strstr(raw, "Nordic.colors") || strstr(raw, "nordic.colors"));
	CHECK(strstr(raw, "desktoptheme/Nordic") ||
	      strstr(raw, "desktoptheme/nordic"));
	free(raw);

	raw = read_rel(e.cfg, "themes/nordic.json");
	CHECK(strstr(raw, "\"name\": \"nordic\"") != NULL);
	CHECK(strstr(raw, "\"plasmaTheme\": \"Nordic\"") ||
	      strstr(raw, "\"plasmaTheme\": \"nordic\""));
	CHECK(strstr(raw, "\"colorScheme\": \"Nordic\"") ||
	      strstr(raw, "\"colorScheme\": \"nordic\""));
	CHECK(strstr(raw, "Nordic.colors\"") ||
	      strstr(raw, "nordic.colors\""));
	free(raw);

	raw = read_rel(e.cfg, "config.json");
	pj = json_decode(raw);
	free(raw);
	CHECK(pj &&
	      near_rgb_json(json_get(pj, "panel"), "background", 46, 52, 64));
	CHECK(near_rgb_json(json_get(pj, "panel"), "text", 216, 222, 233));
	CHECK(near_rgb_json(json_get(pj, "panel"), "selection", 136, 192,
	                    208));
	CHECK(jnum(json_get(pj, "panel"), "thickness") == 44);
	jfree(pj);

	/* Single unambiguous non-exact match + MKD_KDE_STORE_URL override */
	test_write_text(e.curl_log, "");
	CHECK(run_sw(&e, "MKD_KDE_STORE_URL",
	             "https://store.example.test/ocs/v1/content/data", &out,
	             &err, "darker", "-n", NULL) == 0);
	CHECK(has_all(out, "Downloading Nordic-Darker from KDE Store...",
	              "Theme: darker", NULL));
	CHECK(!*err);

	CHECK(file_has(e.curl_log, NULL,
	               "https://store.example.test/ocs/v1/content/data?"
	               "categories=722x104x112&search=darker",
	               "https://store.example.test/files/Nordic-Darker.tar.gz",
	               NULL));
	CHECK(test_is_filef(e.data,
	                    "kde/plasma/desktoptheme/Nordic-Darker/colors"));
	CHECK(test_is_filef(e.data, "kde/color-schemes/Nordic-Darker.colors"));
	CHECK(file_has(e.cfg, "themes/darker.json", "\"name\": \"darker\"",
	               "\"plasmaTheme\": \"Nordic-Darker\"", NULL));
	free(j_both);
	free(j_n2);
	free(t_n1);
	free(t_n2);
	free(out);
	free(err);
	env_free(&e);
}

struct loopback_srv {
	int fd;
	volatile int stop;
};

static void *
loopback_thread(void *arg)
{
	struct loopback_srv *s = (struct loopback_srv *)arg;
	static const char resp[] =
		"HTTP/1.1 200 OK\r\nContent-Length: 13\r\n"
		"Connection: close\r\n\r\n{\"ok\":true}\n\n";
	char req[1024];

	while (!s->stop) {
		int c = accept(s->fd, NULL, NULL);
		if (c < 0)
			break;
		if (recv(c, req, sizeof(req), 0) > 0)
			(void)send(c, resp, sizeof(resp) - 1, 0);
		close(c);
	}
	return NULL;
}

static void
test_libcurl_loopback(const char *tmp)
{
	struct loopback_srv srv = { -1, 0 };
	struct sockaddr_in sa;
	socklen_t sl = sizeof(sa);
	pthread_t th;
	struct ctx c;
	char url[128], *buf = NULL, *out_path, *got;

	memset(&sa, 0, sizeof(sa));
	memset(&c, 0, sizeof(c));
	srv.fd = socket(AF_INET, SOCK_STREAM, 0);
	CHECK(srv.fd >= 0);
	sa.sin_family = AF_INET;
	sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	CHECK(bind(srv.fd, (struct sockaddr *)&sa, sizeof(sa)) == 0);
	CHECK(getsockname(srv.fd, (struct sockaddr *)&sa, &sl) == 0);
	CHECK(listen(srv.fd, 4) == 0);
	CHECK(pthread_create(&th, NULL, loopback_thread, &srv) == 0);

	theme_http_hook = NULL;
	snprintf(url, sizeof(url), "http://127.0.0.1:%d/test",
	         (int)ntohs(sa.sin_port));
	CHECK(http_fetch(&c, url, NULL, &buf) == 0 && buf &&
	      strstr(buf, "\"ok\":true"));
	free(buf);
	out_path = pathf("%s/curl-out.json", tmp);
	CHECK(http_fetch(&c, url, out_path, NULL) == 0);
	got = test_read_alloc(out_path, NULL);
	CHECK(got && strstr(got, "\"ok\":true"));
	free(got);
	free(out_path);
	if (c.curl)
		curl_easy_cleanup(c.curl);

	srv.stop = 1;
	shutdown(srv.fd, SHUT_RDWR);
	close(srv.fd);
	pthread_join(th, NULL);
}

int
main(void)
{
	char tmp[PATH_MAX];

	test_mkdtemp(tmp, sizeof(tmp), "mkd-theme-c-test");
	test_accent_and_tarballs();
	test_status_list_and_vendor(tmp);
	test_export_cache_and_reload(tmp);
	test_curl_breeze_and_librsvg_hint(tmp);
	test_kde_store_install(tmp);
	test_libcurl_loopback(tmp);
	test_rmtree(tmp);
	puts("PASS: theme-switch list, removed flags, accent, cache, vendor, "
	     "KDE v6.8.4/v6.32.0 fetch, KDE Store install, exporters and "
	     "selective reload");
	return 0;
}
