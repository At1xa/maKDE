/* Offline unit & property tests for src/theme-switch.c (0 LuaJIT/tar spawns).
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/types.h>

static pid_t test_spawn_env(char *const argv[], char *const envp[], int in_fd,
                            int out_fd, int err_fd, const char *chdir_to);
static int test_wait_hook(pid_t pid, long *maxrss);

#define mkd_spawn_env test_spawn_env
#define mkd_wait test_wait_hook
#include "../src/theme-switch.c"
#undef mkd_wait
#undef mkd_spawn_env

pid_t mkd_spawn_env(char *const argv[], char *const envp[], int in_fd,
                    int out_fd, int err_fd, const char *chdir_to);
int mkd_wait(pid_t pid, long *maxrss);

#include "helpers.h"

char *argv0 = "theme-switch-c-test";

static int test_hook_rcs[64];
static int test_hook_next;

static pid_t
test_spawn_env(char *const argv[], char *const envp[], int in_fd, int out_fd,
               int err_fd, const char *chdir_to)
{
	int rc, slot;

	if (!theme_exec_hook)
		return mkd_spawn_env(argv, envp, in_fd, out_fd, err_fd,
		                     chdir_to);
	if (err_fd >= 0) {
		int saved = dup(STDERR_FILENO);

		CHECK(saved >= 0);
		fflush(stderr);
		CHECK(dup2(err_fd, STDERR_FILENO) >= 0);
		rc = theme_exec_hook(argv, envp, NULL, 0);
		fflush(stderr);
		CHECK(dup2(saved, STDERR_FILENO) >= 0);
		close(saved);
	} else {
		rc = theme_exec_hook(argv, envp, NULL, 0);
	}
	slot = test_hook_next++ & 63;
	test_hook_rcs[slot] = rc;
	return (pid_t)(100000 + slot);
}

static int
test_wait_hook(pid_t pid, long *maxrss)
{
	if (pid >= 100000 && pid < 100064) {
		if (maxrss)
			*maxrss = 0;
		return test_hook_rcs[pid - 100000];
	}
	return mkd_wait(pid, maxrss);
}

struct test_env {
	char *root, *data, *cfg, *home, *pkg, *tar, *tmpdir;
	char *calls_log, *curl_log, *reload_log, *self;
};

struct kv_file {
	const char *rel, *text;
};

static const char *hook_calls_log;
static const char *hook_reload_log;
static int hook_fail_panel_rsvg;
static int hook_fail_reload_on;
static int hook_reload_calls;
static int hook_saw_no_profile;

static int
env_has_str(char *const ep[], const char *want)
{
	size_t i;

	for (i = 0; ep && ep[i]; i++)
		if (!strcmp(ep[i], want))
			return 1;
	return 0;
}

static void
append_argv_log(const char *path, const char *prefix, char *const av[],
                int start)
{
	FILE *f;
	int i;

	if (!path)
		return;
	f = fopen(path, "ab");
	CHECK(f != NULL);
	if (prefix)
		fputs(prefix, f);
	for (i = start; av[i]; i++) {
		if (prefix || i > start)
			fputc(' ', f);
		fputs(av[i], f);
	}
	fputc('\n', f);
	CHECK(fclose(f) == 0);
}

static int
mock_exec_handler(char *const av[], char *const ep[], const char *lg, int vb)
{
	const char *base, *last = NULL;
	int argc = 0;

	(void)lg;
	(void)vb;
	while (av && av[argc]) {
		last = av[argc];
		argc++;
	}
	CHECK(argc > 0);
	base = strrchr(av[0], '/');
	base = base ? base + 1 : av[0];

	/* In-process mock tar extraction: archive file holds source dir path.
	 */
	if (!strcmp(base, "tar") && argc >= 5 && !strcmp(av[1], "-xf") &&
	    !strcmp(av[3], "-C")) {
		char *src = read_text(av[2]);
		char *dst_name, *dst;
		int rc;

		CHECK(src && *src);
		mkd_chomp(src);
		dst_name = strrchr(src, '/');
		dst = pathf("%s/%s", av[4], dst_name ? dst_name + 1 : src);
		rc = mkd_copy_tree(src, dst, 1);
		free(dst);
		free(src);
		return rc < 0 ? 1 : 0;
	}

	/* In-process mock exporters (0 LuaJIT subprocesses). */
	if (!strcmp(base, "panel-export")) {
		append_argv_log(hook_calls_log, "panel-export", av, 1);
		if (hook_fail_panel_rsvg) {
			fputs("dyld: Library not loaded: librsvg-2.2.dylib\n",
			      stderr);
			return 1;
		}
		test_write_textf(last, "pieces.tsv", "frame\tsouth\t0\n");
		return 0;
	}
	if (!strcmp(base, "tasks-export")) {
		append_argv_log(hook_calls_log, "tasks-export", av, 1);
		test_write_textf(last, "pieces.tsv", "frame\tnormal\t0\n");
		return 0;
	}
	if (!strcmp(base, "buttons-export")) {
		append_argv_log(hook_calls_log, "buttons-export", av, 1);
		test_write_textf(av[1], "close_active@2x.png", "PNG");
		return 0;
	}
	if (!strcmp(base, "aurorae-export")) {
		append_argv_log(hook_calls_log, "aurorae-export", av, 1);
		test_write_textf(last, "close_active@2x.png", "PNG");
		return 0;
	}
	if (!strcmp(base, "icon-export")) {
		append_argv_log(hook_calls_log, "icon-export", av, 1);
		if (argc >= 2 && !strcmp(av[1], "tray"))
			test_write_textf(last, "colors", "text=17,34,51\n");
		else
			test_write_textf(last, "places/folder/256.png", "PNG");
		return 0;
	}

	/* In-process mock mkd reload invocation. */
	hook_reload_calls++;
	hook_saw_no_profile = env_has_str(ep, "MKD_NO_PROFILE=1");
	if (!hook_saw_no_profile) {
		fputs("MISSING_NO_PROFILE\n", stderr);
		return 98;
	}
	append_argv_log(hook_reload_log, NULL, av, 1);
	if (hook_fail_reload_on && last && !strcmp(last, "1")) {
		fputs("FAIL_PHASE_1\n", stderr);
		return 1;
	}
	return 0;
}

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

static void
apply_switch_env(const struct test_env *e, const char *ek, const char *ev)
{
	static const char *const unset_vars[] = {
		"XDG_DATA_HOME",       "XDG_CONFIG_HOME",  "MKD_VENDOR_DIR",
		"MKD_THEME_NO_RELOAD", "MKD_VERBOSE",      "MKD_LOOK_AND_FEEL",
		"MKD_THEME",           "MKD_COLOR_SCHEME", "MKD_ICON_THEME",
		"MKD_KDE_STORE_URL",   "MKD_NO_PROFILE",
	};
	size_t i;

	CHECK(setenv("HOME", e->home, 1) == 0);
	CHECK(setenv("TMPDIR", e->tmpdir, 1) == 0);
	CHECK(setenv("MKD_TEST_OFFLINE", "1", 1) == 0);
	CHECK(setenv("MKD_DATA_DIR", e->data, 1) == 0);
	CHECK(setenv("MKD_CONFIG_DIR", e->cfg, 1) == 0);
	for (i = 0; i < LEN(unset_vars); i++)
		unsetenv(unset_vars[i]);
	if (ek && ev)
		CHECK(setenv(ek, ev, 1) == 0);
}

/* 0-fork in-process capture of stdout/stderr using temp files. */
static int
run_switch_captured(const struct test_env *e, const char *ek, const char *ev,
                    int argc, char **argv, char **out, char **err)
{
	char po[PATH_MAX], pe[PATH_MAX];
	int so, se, fo, fe, rc;

	free(*out);
	free(*err);
	*out = NULL;
	*err = NULL;
	snprintf(po, sizeof(po), "%s/cap.out", e->tmpdir);
	snprintf(pe, sizeof(pe), "%s/cap.err", e->tmpdir);
	fo = open(po, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	fe = open(pe, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	CHECK(fo >= 0 && fe >= 0);
	fflush(stdout);
	fflush(stderr);
	so = dup(STDOUT_FILENO);
	se = dup(STDERR_FILENO);
	CHECK(so >= 0 && se >= 0);
	CHECK(dup2(fo, STDOUT_FILENO) >= 0 && dup2(fe, STDERR_FILENO) >= 0);
	close(fo);
	close(fe);

	apply_switch_env(e, ek, ev);
	hook_calls_log = e->calls_log;
	hook_reload_log = e->reload_log;
	theme_exec_hook = mock_exec_handler;
	rc = mkd_theme_switch(e->root, e->self, e->cfg, argc, argv);

	fflush(stdout);
	fflush(stderr);
	CHECK(dup2(so, STDOUT_FILENO) >= 0 && dup2(se, STDERR_FILENO) >= 0);
	close(so);
	close(se);
	*out = test_read_alloc(po, NULL);
	*err = test_read_alloc(pe, NULL);
	unlink(po);
	unlink(pe);
	return rc;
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
write_stub_exporters(const char *build_dir)
{
	static const char *const tools[5] = {
		"panel-export",   "tasks-export", "buttons-export",
		"aurorae-export", "icon-export",
	};
	char *p;
	size_t i;

	for (i = 0; i < LEN(tools); i++) {
		p = pathf("%s/%s", build_dir, tools[i]);
		test_write_exec(p, "");
		free(p);
	}
}

struct mock_http_rule {
	const char *match;
	const char *file_path;
	const char *body;
};
static const char *mock_http_log_path;
static struct mock_http_rule mock_http_rules[24];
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

/* Mock archive: stores the source directory path (0 tar subprocesses). */
static void
make_mock_tar(const char *tar_dir, const char *tar_name, const char *pkg_dir,
              const char *item)
{
	char *out = pathf("%s/%s", tar_dir, tar_name);
	char *src = pathf("%s/%s\n", pkg_dir, item);

	test_write_text(out, src);
	free(src);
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
	make_mock_tar(e->tar, tar_name, e->pkg, bundle);
	free(pcol);
	free(scol);
}

static void
env_init(struct test_env *e, const char *tmp, const char *tag)
{
	char *bdir;

	memset(e, 0, sizeof(*e));
	e->root = pathf("%s/%s/root", tmp, tag);
	e->data = pathf("%s/%s/data", tmp, tag);
	e->cfg = pathf("%s/%s/cfg", tmp, tag);
	e->home = pathf("%s/%s/home", tmp, tag);
	e->pkg = pathf("%s/%s/pkg", tmp, tag);
	e->tar = pathf("%s/%s/tar", tmp, tag);
	e->tmpdir = pathf("%s/%s/tmpdir", tmp, tag);
	e->calls_log = pathf("%s/%s/calls.log", tmp, tag);
	e->curl_log = pathf("%s/%s/curl.log", tmp, tag);
	e->reload_log = pathf("%s/%s/reload.log", tmp, tag);
	e->self = copy_string("mkd");
	mkdir_p(e->data);
	mkdir_p(e->home);
	mkdir_p(e->tar);
	mkdir_p(e->tmpdir);
	mock_http_reset(NULL, 1);
	hook_fail_panel_rsvg = 0;
	hook_fail_reload_on = 0;
	bdir = pathf("%s/build", e->root);
	write_stub_exporters(bdir);
	free(bdir);
	test_write_textf(e->root, "config/panel.json", "{}\n");
	test_write_textf(e->root, "config/icons.tsv",
	                 "place\tfolder\tplaces/folder\tnote\n");
}

static void
env_free(struct test_env *e)
{
	free(e->root);
	free(e->data);
	free(e->cfg);
	free(e->home);
	free(e->pkg);
	free(e->tar);
	free(e->tmpdir);
	free(e->calls_log);
	free(e->curl_log);
	free(e->reload_log);
	free(e->self);
}

static void
test_slug_idempotence_and_tarballs(void)
{
	static const char *const slugs[] = {
		"oxygen",
		"[beta] Sumac Night Molten Glass",
		"../escape/theme",
		"///...",
		"",
		"A B/C:D*E?F",
		"foo--bar_baz.1",
		"...leading",
	};
	static const char *const tars[5][2] = {
		{ "libplasma", "v6.8.4" },     { "breeze", "v6.8.4" },
		{ "oxygen", "v6.8.4" },        { "breeze-icons", "v6.32.0" },
		{ "oxygen-icons", "v6.32.0" },
	};
	char s1[128], s2[128], hex[8] = "";
	int has = 1, rgb[3] = { 0 };
	const struct kde_source *s;
	size_t i, j;

	/* sanitize_slug: charset safety, no leading ./, non-empty, idempotent.
	 */
	for (i = 0; i < LEN(slugs); i++) {
		sanitize_slug(slugs[i], s1, sizeof(s1));
		if (*slugs[i]) {
			CHECK(s1[0] != '\0' && s1[0] != '.' && s1[0] != '/');
			for (j = 0; s1[j]; j++) {
				unsigned char ch = (unsigned char)s1[j];
				CHECK(isalnum(ch) || strchr("-_.", ch));
			}
		}
		sanitize_slug(s1, s2, sizeof(s2));
		CHECK(!strcmp(s1, s2));
	}

	/* Accent "none" clearing + tarball registry. */
	CHECK(parse_accent_spec("none", &has, hex, rgb) == 0 && has == 0 &&
	      hex[0] == '\0');
	CHECK(parse_accent_spec("#3DAEE9", &has, hex, rgb) == 0 && has == 1 &&
	      !strcmp(hex, "#3daee9"));
	CHECK(parse_accent_spec("bad", &has, hex, rgb) < 0);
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
	struct test_env e;
	char *out = NULL, *err = NULL, *out2 = NULL, *err2 = NULL;

	env_init(&e, tmp, "s");
	write_files(e.root, root_files, LEN(root_files));
	test_write_textf(
		e.cfg, "config.json",
		"{\"panel\":{\"background\":[0.9,0.9,0.9],\"text\":[0.1,0.1,"
		"0.1],\"selection\":[0.2,0.4,0.8],\"selectionText\":[1,1,1],"
		"\"thickness\":52,\"floating\":true}}\n");

	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-h", NULL) == 0);
	CHECK(has_all(out, "-a COLOR", "-r", "-i [1|0|-s]", NULL) && !*err);

	/* Default status matches explicit -s; verbose matches MKD_VERBOSE. */
	CHECK(run_sw(&e, NULL, NULL, &out, &err, NULL) == 0);
	CHECK(run_sw(&e, NULL, NULL, &out2, &err2, "-s", NULL) == 0);
	CHECK(!strcmp(out, out2) && strstr(out, "(not installed)") &&
	      !strstr(out, "  panel:") && !strstr(out, "Config:"));
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-s", "-v", NULL) == 0);
	CHECK(has_all(out, "  panel: ", "(missing)",
	              "Config: ", "  selectionText: ", NULL));
	CHECK(run_sw(&e, "MKD_VERBOSE", "1", &out2, &err2, NULL) == 0 &&
	      !strcmp(out2, out));

	/* Custom themes discovered across KDE search directories. */
	write_files(e.data, kde_files, LEN(kde_files));
	test_write_textf(e.home,
	                 ".local/share/plasma/desktoptheme/custom-plasma/"
	                 "colors",
	                 "[Colors:Window]\nBackgroundNormal=1,2,3\n");
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-l", NULL) == 0 && !*err);
	CHECK(strstr(out, "Default: oxygen\n") != NULL);
	CHECK(list_line_has(out, "Look-and-Feel: ", "org.example.custom"));
	CHECK(list_line_has(out, "Desktop themes: ", "custom-plasma"));
	CHECK(list_line_has(out, "Color schemes: ", "CustomScheme"));
	CHECK(list_line_has(out, "Icon themes: ", "custom-icons"));
	CHECK(list_line_has(out, "Aurorae decorations: ", "custom-deco"));

	/* Local vendor lookup exports oxygen offline without HTTP. */
	write_files(e.root, vendor_files, LEN(vendor_files));
	test_write_text(e.calls_log, "");
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "oxygen", "-n", NULL) == 0);
	CHECK(has_all(out, "Loading oxygen sources from ", "Theme: oxygen",
	              NULL) &&
	      !strstr(out, "Downloading "));
	CHECK(test_is_filef(e.data, "assets/panel/pieces.tsv") &&
	      test_is_filef(e.data, "assets/dock/pieces.tsv") &&
	      test_is_filef(e.data, "assets/tasks/pieces.tsv") &&
	      test_is_filef(e.data, "assets/tabbar/pieces.tsv") &&
	      test_is_filef(e.data, "assets/buttons/close_active@2x.png") &&
	      test_is_filef(e.data, "assets/tray/colors") &&
	      test_is_filef(e.data, "assets/icons/places/folder/256.png"));
	CHECK(file_has(e.cfg, "themes/oxygen.json", "\"name\": \"oxygen\"",
	               "\"lookAndFeel\": \"org.kde.oxygen\"",
	               "\"plasmaTheme\": \"oxygen\"",
	               "\"colorScheme\": \"OxygenDark\"",
	               "\"iconTheme\": \"oxygen\"", NULL));

	/* Status reports installed; second switch hits cache (0 exports). */
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-s", NULL) == 0 &&
	      strstr(out, "(installed)") != NULL);
	test_write_text(e.calls_log, "");
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "oxygen", "-n", NULL) == 0);
	CHECK(strstr(out, "Loading theme oxygen from ") != NULL &&
	      file_eq(e.calls_log, ""));

	/* Invalid accent & option errors return rc 2. */
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "oxygen", "-a", "badcolor",
	             NULL) == 2 &&
	      strstr(err, "invalid -a"));
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-s", "oxygen", NULL) == 2 &&
	      strstr(err, "unexpected argument"));
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "-l", "oxygen", NULL) == 2 &&
	      strstr(err, "unexpected argument"));
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "--unknown-flag", NULL) ==
	              2 &&
	      strstr(err, "unknown option"));

	free(out);
	free(err);
	free(out2);
	free(err2);
	env_free(&e);
}

static void
test_export_cache_and_64_reload_algebra(const char *tmp)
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
	static const char *const mod_files[6] = {
		"panel/restore.pending", "on/menu-bar",
		"on/dock-background",    "on/dock-finder-icon",
		"on/dock-trash-icon",    "on/finder-folder-previews",
	};
	static const char *const mod_flags[6] = {
		"-p",
		"-m",
		"-d background",
		"-d finder-icon",
		"-d trash-icon",
		"-f folder-previews",
	};
	struct test_env e;
	char *kde, *out = NULL, *err = NULL, *raw, *tmp_state, fmt[64];
	char want_ver[64], slug[128], meta_rel[256];
	CFTypeRef pj, mj;
	int mask, bit;

	env_init(&e, tmp, "e");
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

	/* Full export with -a + -d. */
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "org.example.synth", "-a",
	             "#3DAEE9", "-d", "synth-deco", "-n", NULL) == 0);
	raw = test_read_alloc(e.calls_log, NULL);
	CHECK(has_all(raw, "panel-export --data-dir ", "--scheme-colors ",
	              "--accent #3daee9", "tasks-export --data-dir ",
	              "tasks-export --tabbar --data-dir ",
	              "aurorae-export --colors ", "icon-export tray --plasma ",
	              "icon-export icons --icons ", "--table ", NULL));
	free(raw);

	/* Verify config.json decoded values (no brittle whitespace checks). */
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
	CHECK(jbool(json_get(pj, "panel"), "useThemeFont") == 0);
	CHECK(jtext_buf(json_get(json_get(pj, "panel"), "clock"), "format",
	                fmt, sizeof(fmt)) &&
	      !strcmp(fmt, "HH:mm"));
	CHECK(mj && near_rgb_json(mj, "selection", 61, 174, 233) &&
	      jnum(mj, "thickness") == 24);
	jfree(pj);

	/* Cache metadata uses CACHE_TAG (never hardcoded literal); hit skips
	 * exporters; -r rebuilds. */
	sanitize_slug("org.example.synth", slug, sizeof(slug));
	snprintf(meta_rel, sizeof(meta_rel),
	         "cache/%s-3daee9-deco-synth-deco-%s/theme.meta", slug,
	         CACHE_TAG);
	snprintf(want_ver, sizeof(want_ver), "version=%s\n", CACHE_TAG);
	CHECK(file_has(e.data, meta_rel, want_ver, NULL));

	test_write_text(e.calls_log, "");
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "org.example.synth", "-a",
	             "#3daee9", "-d", "synth-deco", "-n", NULL) == 0);
	CHECK(file_eq(e.calls_log, ""));
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "org.example.synth", "-a",
	             "#3daee9", "-d", "synth-deco", "-rn", NULL) == 0);
	CHECK(file_has(e.calls_log, NULL, "panel-export", NULL));

	/* Exhaustive 2^6 = 64 reload bitmask algebra directly against
	 * reload_active_modules() (0 subprocesses, 0 asset swaps):
	 * (a) MKD_NO_PROFILE=1 always set
	 * (b) all '0' (off) precede all '1' (on)
	 * (c) bit 0 (-p) suppresses bit 1 (-m). */
	tmp_state = pathf("%s/makde", e.tmpdir);
	{
		struct ctx rc_ctx = { 0 };
		struct spec rc_sp = { 0 };
		char lg[PATH_MAX];
		int saved_out, devnull;

		rc_ctx.ds = tmp_state;
		rc_ctx.sf = e.self;
		rc_ctx.cg = e.cfg;
		apply_switch_env(&e, NULL, NULL);
		hook_calls_log = e.calls_log;
		hook_reload_log = e.reload_log;
		theme_exec_hook = mock_exec_handler;

		fflush(stdout);
		saved_out = dup(STDOUT_FILENO);
		devnull = open("/dev/null", O_WRONLY);
		CHECK(saved_out >= 0 && devnull >= 0);
		CHECK(dup2(devnull, STDOUT_FILENO) >= 0);
		close(devnull);

		for (mask = 0; mask < 64; mask++) {
			struct mkd_sb want = { 0 };
			int eff = (mask & 1) ? (mask & ~2) : mask;
			int phase, rel = 0;

			test_rmtree(tmp_state);
			test_write_text(e.reload_log, "");
			hook_reload_calls = 0;
			hook_saw_no_profile = 0;
			lg[0] = '\0';
			for (bit = 0; bit < 6; bit++)
				if (mask & (1 << bit))
					test_write_textf(tmp_state,
					                 mod_files[bit], "");

			CHECK(reload_active_modules(&rc_ctx, &rc_sp, e.tmpdir,
			                            &rel, lg) == 0);
			if (*lg)
				unlink(lg);
			if (!eff) {
				CHECK(rel == 0 && hook_reload_calls == 0 &&
				      file_eq(e.reload_log, ""));
				continue;
			}
			CHECK(rel == 1 && hook_reload_calls == 1 &&
			      hook_saw_no_profile == 1);
			for (phase = 0; phase < 2; phase++) {
				for (bit = 0; bit < 6; bit++) {
					if (!(eff & (1 << bit)))
						continue;
					if (want.len)
						mkd_sb_addc(&want, ' ');
					mkd_sb_addf(&want, "%s %d",
					            mod_flags[bit], phase);
				}
			}
			mkd_sb_addc(&want, '\n');
			CHECKF(file_eq(e.reload_log, want.data),
			       "mask=0x%x want='%s'", mask, want.data);
			mkd_sb_free(&want);
		}

		fflush(stdout);
		CHECK(dup2(saved_out, STDOUT_FILENO) >= 0);
		close(saved_out);
	}

	/* End-to-end run_sw() reload wiring check. */
	test_rmtree(tmp_state);
	test_write_text(e.reload_log, "");
	hook_reload_calls = 0;
	hook_saw_no_profile = 0;
	test_write_textf(tmp_state, "on/menu-bar", "");
	test_write_textf(tmp_state, "on/dock-background", "");
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "org.example.synth", "-a",
	             "#3daee9", "-d", "synth-deco", NULL) == 0);
	CHECK(hook_reload_calls == 1 && hook_saw_no_profile == 1 &&
	      file_eq(e.reload_log,
	              "-m 0 -d background 0 -m 1 -d background 1\n"));

	/* Window-buttons + failure propagation leaves MKD_NO_PROFILE unset. */
	test_rmtree(tmp_state);
	test_write_text(e.reload_log, "");
	test_write_textf(tmp_state, "on/menu-bar", "");
	test_write_textf(tmp_state, "on/window-buttons", "");
	hook_fail_reload_on = 1;
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "org.example.synth", "-a",
	             "#3daee9", "-d", "synth-deco", NULL) == 1);
	CHECK(strstr(err, "reload active modules failed") != NULL &&
	      file_eq(e.reload_log, "-m 0 -b 0 -m 1 -b 1\n"));
	hook_fail_reload_on = 0;
	CHECK(getenv("MKD_NO_PROFILE") == NULL);

	/* Shared mkd_reload_active() hot-reload (stop_first=0) for -p / -m,
	 * and mkd -t -a COLOR without repeating the active theme name. */
	{
		int rel = 0;

		test_rmtree(tmp_state);
		test_write_text(e.reload_log, "");
		hook_reload_calls = 0;
		hook_saw_no_profile = 0;
		test_write_textf(tmp_state, "on/menu-bar", "");
		CHECK(mkd_reload_active(e.self, tmp_state, e.cfg,
		                        MKD_RELOAD_MENUBAR, 0, NULL, 0,
		                        &rel) == 0 &&
		      rel == 1 && hook_reload_calls == 1 &&
		      hook_saw_no_profile == 1 &&
		      file_eq(e.reload_log, "-m 1\n"));
		/* Panel suppresses menubar hot-reload. */
		test_write_text(e.reload_log, "");
		hook_reload_calls = 0;
		test_write_textf(tmp_state, "panel/restore.pending", "");
		CHECK(mkd_reload_active(e.self, tmp_state, e.cfg,
		                        MKD_RELOAD_MENUBAR, 0, NULL, 0,
		                        &rel) == 0 &&
		      rel == 0 && hook_reload_calls == 0);
		CHECK(mkd_reload_active(e.self, tmp_state, e.cfg,
		                        MKD_RELOAD_PANEL, 0, NULL, 0,
		                        &rel) == 0 &&
		      rel == 1 && file_eq(e.reload_log, "-p 1\n"));
		/* -t -a COLOR without NAME updates active theme & reloads. */
		test_rmtree(tmp_state);
		test_write_text(e.reload_log, "");
		test_write_textf(tmp_state, "on/menu-bar", "");
		CHECK(run_sw(&e, NULL, NULL, &out, &err, "-a", "#ff5500",
		             NULL) == 0 &&
		      file_has(e.cfg, "config.json", "#ff5500", NULL) &&
		      file_eq(e.reload_log, "-m 0 -m 1\n"));
	}

	/* Multi-word name & case/separator canonicalization share cache. */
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
		test_write_text(e.calls_log, "");
		CHECK(run_sw(&e, NULL, NULL, &out, &err, "Sumac-Glass", "-n",
		             NULL) == 0 &&
		      file_eq(e.calls_log, ""));
	}

	test_rmtree(tmp_state);
	free(tmp_state);
	free(out);
	free(err);
	env_free(&e);
}

static void
test_breeze_fetch_and_librsvg_hint(const char *tmp)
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
	char *out = NULL, *err = NULL, *t_lp, *t_br, *t_bi;

	env_init(&e, tmp, "d");
	test_write_textf(e.cfg, "config.json", "{\"panel\":{}}\n");
	write_files(e.pkg, pkg_files, LEN(pkg_files));
	make_mock_tar(e.tar, "libplasma.tar.gz", e.pkg, "libplasma-v6.8.4");
	make_mock_tar(e.tar, "breeze.tar.gz", e.pkg, "breeze-v6.8.4");
	make_mock_tar(e.tar, "breeze-icons.tar.gz", e.pkg,
	              "breeze-icons-v6.32.0");

	t_lp = pathf("%s/libplasma.tar.gz", e.tar);
	t_br = pathf("%s/breeze.tar.gz", e.tar);
	t_bi = pathf("%s/breeze-icons.tar.gz", e.tar);
	mock_http_reset(NULL, 0);
	mock_http_add("libplasma-v6.8.4", t_lp, NULL);
	mock_http_add("breeze-icons-v6.32.0", t_bi, NULL);
	mock_http_add("breeze-v6.8.4", t_br, NULL);

	CHECK(run_sw(&e, NULL, NULL, &out, &err, "breeze-dark", "-n", NULL) ==
	      0);
	CHECK(test_is_filef(e.data, "kde/color-schemes/BreezeDark.colors") &&
	      test_is_filef(e.data, "kde/icons/breeze-dark/index.theme"));

	/* Poison HTTP; -r must NOT re-download already installed sources. */
	mock_http_reset(NULL, 1);
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "breeze-dark", "-rn", NULL) ==
	              0 &&
	      !strstr(out, "Downloading "));

	/* Missing librsvg error surfaces Homebrew install hint in-process. */
	hook_fail_panel_rsvg = 1;
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "breeze-dark", "-rn", NULL) ==
	              1 &&
	      strstr(err, "Install librsvg via Homebrew") != NULL);
	hook_fail_panel_rsvg = 0;

	free(t_lp);
	free(t_br);
	free(t_bi);
	free(out);
	free(err);
	env_free(&e);
}

static void
test_ocs_disambiguation(const char *tmp)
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
	char *out = NULL, *err = NULL, *raw, *j_both, *j_n2, *t_n1, *t_n2;
	CFTypeRef pj;

	env_init(&e, tmp, "k");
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

	j_both = pathf("{\"ocs\":{\"meta\":{\"status\":\"ok\"},"
	               "\"data\":[%s,%s]}}",
	               n1, n2);
	j_n2 = pathf("{\"ocs\":{\"meta\":{\"status\":\"ok\"},"
	             "\"data\":[%s]}}",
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

	/* 1. 0 results -> unknown theme rc 1. */
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "missing", "-n", NULL) == 1 &&
	      strstr(err, "unknown theme: missing"));

	/* 2. >1 non-exact results -> ambiguous list, 0 downloads/exports. */
	test_write_text(e.curl_log, "");
	test_write_text(e.calls_log, "");
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "nord", "-n", NULL) == 1 &&
	      !*err);
	CHECK(has_all(out, "No exact match for 'nord'; similar themes:\n",
	              "Nordic", "Nordic-Darker", NULL));
	CHECK(file_eq(e.calls_log, "") &&
	      !file_has(e.curl_log, NULL, "files/Nordic", NULL));

	/* 3. >1 results with exact match -> installs exact match only. */
	test_write_text(e.curl_log, "");
	test_write_text(e.calls_log, "");
	CHECK(run_sw(&e, NULL, NULL, &out, &err, "nordic", "-n", NULL) == 0 &&
	      !*err);
	raw = test_read_alloc(e.curl_log, NULL);
	CHECK(strstr(raw, "files/Nordic.tar.gz") &&
	      !strstr(raw, "Nordic-Darker.tar.gz"));
	free(raw);
	raw = read_rel(e.cfg, "config.json");
	pj = json_decode(raw);
	free(raw);
	CHECK(pj &&
	      near_rgb_json(json_get(pj, "panel"), "background", 46, 52, 64) &&
	      jnum(json_get(pj, "panel"), "thickness") == 44);
	jfree(pj);

	/* 4. Single unambiguous non-exact match + MKD_KDE_STORE_URL override.
	 */
	test_write_text(e.curl_log, "");
	CHECK(run_sw(&e, "MKD_KDE_STORE_URL",
	             "https://store.example.test/ocs/v1/content/data", &out,
	             &err, "darker", "-n", NULL) == 0 &&
	      !*err);
	CHECK(file_has(e.curl_log, NULL, "store.example.test/ocs/v1/",
	               "Nordic-Darker.tar.gz", NULL));
	CHECK(file_has(e.cfg, "themes/darker.json",
	               "\"plasmaTheme\": \"Nordic-Darker\"", NULL));

	free(j_both);
	free(j_n2);
	free(t_n1);
	free(t_n2);
	free(out);
	free(err);
	env_free(&e);
}

static void
test_store_url_install(const char *tmp)
{
	static const char *const base =
		"https://store.example.test/ocs/v1/content/data";
	static const char *const j_col =
		"{\"status\":\"ok\",\"data\":[{\"id\":2111456,"
		"\"name\":\"Commonality Sol\",\"typeid\":112,"
		"\"downloadname1\":\"CommonalitySol.colors\","
		"\"downloadlink1\":"
		"\"https://store.example.test/files/"
		"CommonalitySol.colors\"}]}";
	static const char *const j_pl =
		"{\"status\":\"ok\",\"data\":[{\"id\":2111450,"
		"\"name\":\"Commonality Sol\",\"typeid\":104,"
		"\"downloadname1\":\"solplasma.tar.gz\","
		"\"downloadlink1\":"
		"\"https://store.example.test/files/solplasma.tar.gz\"}]}";
	static const char *const j_deco =
		"{\"status\":\"ok\",\"data\":[{\"id\":2136529,"
		"\"name\":\"Commonality Sol\",\"typeid\":717,"
		"\"downloadname1\":\"soldeco.tar.xz\","
		"\"downloadlink1\":"
		"\"https://store.example.test/files/soldeco.tar.xz\"}]}";
	static const char *const j_ico =
		"{\"status\":\"ok\",\"data\":[{\"id\":2346407,"
		"\"name\":\"Commonality Sol\",\"typeid\":132,"
		"\"downloadname1\":\"solicons.tar.xz\","
		"\"downloadlink1\":"
		"\"https://store.example.test/files/solicons.tar.xz\"}]}";
	static const char *const j_miss =
		"{\"status\":\"failed\",\"statuscode\":999,"
		"\"message\":\"unknown request\"}";
	struct test_env e;
	char id[32], *out = NULL, *err = NULL, *raw;
	char *f_col, *t_pl, *t_deco, *t_ico;
	CFTypeRef pj;

	CHECK(parse_store_id("https://store.kde.org/p/2111456", id,
	                     sizeof(id)) &&
	      !strcmp(id, "2111456"));
	CHECK(parse_store_id("https://store.kde.org/p/2111456/", id,
	                     sizeof(id)) &&
	      !strcmp(id, "2111456"));
	CHECK(parse_store_id("https://www.pling.com/p/2137529?a=1#files", id,
	                     sizeof(id)) &&
	      !strcmp(id, "2137529"));
	CHECK(parse_store_id("http://www.kde-look.org/s/KDE/p/2136529", id,
	                     sizeof(id)) &&
	      !strcmp(id, "2136529"));
	CHECK(parse_store_id("https://www.opendesktop.org/p/2346407", id,
	                     sizeof(id)) &&
	      !strcmp(id, "2346407"));
	CHECK(!parse_store_id("https://example.com/p/2111456", id,
	                      sizeof(id)));
	CHECK(!parse_store_id("https://evilpling.com/p/2111456", id,
	                      sizeof(id)));
	CHECK(!parse_store_id("https://store.kde.org/p/abc", id, sizeof(id)));
	CHECK(!parse_store_id("https://store.kde.org/p/", id, sizeof(id)));
	CHECK(!parse_store_id("Commonality Sol", id, sizeof(id)));

	env_init(&e, tmp, "u");
	test_write_textf(
		e.cfg, "config.json",
		"{\"theme\":\"oxygen\",\"panel\":{\"thickness\":48}}\n");
	test_write_textf(e.data, "kde/plasma/desktoptheme/oxygen/colors",
	                 "[Colors:Window]\nBackgroundNormal=20,20,20\n"
	                 "ForegroundNormal=230,230,230\n");
	test_write_textf(e.data, "kde/plasma/desktoptheme/breeze/colors",
	                 "[Colors:Window]\nBackgroundNormal=239,240,241\n");
	test_write_textf(e.data, "kde/icons/oxygen/index.theme",
	                 "[Icon Theme]\nName=Oxygen\n");

	f_col = pathf("%s/CommonalitySol.colors", e.pkg);
	test_write_text(f_col,
	                "[Colors:Window]\nBackgroundNormal=178,195,212\n"
	                "ForegroundNormal=20,25,30\n"
	                "[Colors:Selection]\nBackgroundNormal=90,120,160\n"
	                "ForegroundNormal=255,250,240\n");
	make_store_pkg(&e, "solplasma", "64,72,80", "240,240,240",
	               "100,150,200", "255,255,255");
	t_pl = pathf("%s/solplasma.tar.gz", e.tar);

	test_write_textf(e.pkg, "deco-bundle/commonalitysol/close.svg",
	                 "<svg/>");
	make_mock_tar(e.tar, "soldeco.tar.xz", e.pkg, "deco-bundle");
	t_deco = pathf("%s/soldeco.tar.xz", e.tar);

	test_write_textf(e.pkg, "ico-bundle/commonality/index.theme",
	                 "[Icon Theme]\nName=Commonality\n");
	make_mock_tar(e.tar, "solicons.tar.xz", e.pkg, "ico-bundle");
	t_ico = pathf("%s/solicons.tar.xz", e.tar);

	mock_http_reset(e.curl_log, 0);
	mock_http_add("/content/data/2111456?format=json", NULL, j_col);
	mock_http_add("/content/data/2111450?format=json", NULL, j_pl);
	mock_http_add("/content/data/2136529?format=json", NULL, j_deco);
	mock_http_add("/content/data/2346407?format=json", NULL, j_ico);
	mock_http_add("/content/data/999999999?format=json", NULL, j_miss);
	mock_http_add("/files/CommonalitySol.colors", f_col, NULL);
	mock_http_add("/files/solplasma.tar.gz", t_pl, NULL);
	mock_http_add("/files/soldeco.tar.xz", t_deco, NULL);
	mock_http_add("/files/solicons.tar.xz", t_ico, NULL);

	/* 1. Direct color-scheme URL installs and applies onto active theme.
	 */
	test_write_text(e.curl_log, "");
	CHECK(run_sw(&e, "MKD_KDE_STORE_URL", base, &out, &err,
	             "https://store.kde.org/p/2111456", "-n", NULL) == 0 &&
	      !*err);
	CHECK(strstr(out, "Theme: CommonalitySol"));
	CHECK(file_has(e.curl_log, NULL, "/content/data/2111456?format=json",
	               "/files/CommonalitySol.colors", NULL));
	CHECK(test_is_filef(e.data,
	                    "kde/color-schemes/CommonalitySol.colors"));
	CHECK(file_has(e.cfg, "themes/CommonalitySol.json",
	               "\"colorScheme\": \"CommonalitySol\"",
	               "\"plasmaTheme\": \"oxygen\"", NULL));
	CHECK(test_is_filef(e.data, "cache/commonalitysol-default-" CACHE_TAG
	                            "/theme.meta"));
	raw = read_rel(e.cfg, "config.json");
	pj = json_decode(raw);
	free(raw);
	CHECK(pj && near_rgb_json(json_get(pj, "panel"), "background", 178,
	                          195, 212));
	jfree(pj);

	/* 2. Direct Pling desktop-theme URL installs and switches theme. */
	CHECK(run_sw(&e, "MKD_KDE_STORE_URL", base, &out, &err,
	             "https://www.pling.com/p/2111450/", "-n", NULL) == 0 &&
	      !*err);
	CHECK(file_has(e.cfg, "themes/solplasma.json",
	               "\"plasmaTheme\": \"solplasma\"", NULL));

	/* 3. -d <URL> installs Aurorae decoration onto active theme. */
	test_write_text(e.calls_log, "");
	CHECK(run_sw(&e, "MKD_KDE_STORE_URL", base, &out, &err, "-d",
	             "https://store.kde.org/p/2136529", "-n", NULL) == 0 &&
	      !*err);
	CHECK(file_has(e.calls_log, NULL, "aurorae-export", "commonalitysol",
	               NULL));
	CHECK(file_has(e.cfg, "themes/solplasma.json",
	               "\"decoration\":", "commonalitysol", NULL));

	/* 4. Direct icon-theme URL updates active theme icons, keeping deco.
	 */
	test_write_text(e.calls_log, "");
	CHECK(run_sw(&e, "MKD_KDE_STORE_URL", base, &out, &err,
	             "https://store.kde.org/p/2346407", "-n", NULL) == 0 &&
	      !*err);
	CHECK(file_has(e.calls_log, NULL, "icon-export icons --icons ",
	               "icons/commonality", NULL));
	CHECK(file_has(e.cfg, "themes/solplasma.json",
	               "\"iconTheme\": \"commonality\"", "commonalitysol",
	               NULL));

	/* 5. Direct Aurorae URL without -d applies decoration to active theme.
	 */
	CHECK(run_sw(&e, "MKD_KDE_STORE_URL", base, &out, &err,
	             "https://store.kde.org/p/2136529", "-n", NULL) == 0 &&
	      !*err);

	/* 6. Error paths: unsupported host, missing ID, non-deco URL for -d.
	 */
	test_write_text(e.curl_log, "");
	CHECK(run_sw(&e, "MKD_KDE_STORE_URL", base, &out, &err,
	             "https://example.com/p/2111456", "-n", NULL) == 1 &&
	      strstr(err, "unsupported KDE Store URL") &&
	      file_eq(e.curl_log, ""));
	CHECK(run_sw(&e, "MKD_KDE_STORE_URL", base, &out, &err,
	             "https://store.kde.org/p/999999999", "-n", NULL) == 1 &&
	      strstr(err, "KDE Store item not found: 999999999"));
	CHECK(run_sw(&e, "MKD_KDE_STORE_URL", base, &out, &err, "-d",
	             "https://store.kde.org/p/2111456", "-n", NULL) == 1 &&
	      strstr(err, "decoration not found"));

	free(f_col);
	free(t_pl);
	free(t_deco);
	free(t_ico);
	free(out);
	free(err);
	env_free(&e);
}

static void
test_lnf_fallback_subcomponents(const char *tmp)
{
	static const char *const base =
		"https://store.example.test/ocs/v1/content/data";
	static const char *const j_empty = "{\"status\":\"ok\",\"data\":[]}";
	static const char *const j_lnf_id =
		"{\"status\":\"ok\",\"data\":[{\"id\":2137529,"
		"\"name\":\"Commonality Sol\",\"typeid\":722,"
		"\"downloadname1\":\"commsol-global.tar.xz\","
		"\"downloadlink1\":"
		"\"https://store.example.test/files/"
		"commsol-global.tar.xz\"}]}";
	static const char *const j_multi =
		"{\"status\":\"ok\",\"data\":["
		"{\"id\":2111456,\"name\":\"Commonality Sol\",\"typeid\":112,"
		"\"downloadname1\":\"CommonalitySol.colors\","
		"\"downloadlink1\":"
		"\"https://store.example.test/files/CommonalitySol.colors\"},"
		"{\"id\":2137529,\"name\":\"Commonality Sol\",\"typeid\":722,"
		"\"downloadname1\":\"commsol-global.tar.xz\","
		"\"downloadlink1\":"
		"\"https://store.example.test/files/commsol-global.tar.xz\"}"
		"]}";
	static const char *const j_pl =
		"{\"status\":\"ok\",\"data\":[{\"id\":2111450,"
		"\"name\":\"Commonality Sol\",\"typeid\":104,"
		"\"downloadname1\":\"commsol-plasma.tar.xz\","
		"\"downloadlink1\":"
		"\"https://store.example.test/files/"
		"commsol-plasma.tar.xz\"}]}";
	static const char *const j_col =
		"{\"status\":\"ok\",\"data\":[{\"id\":2111456,"
		"\"name\":\"Commonality Sol\",\"typeid\":112,"
		"\"downloadname1\":\"CommonalitySol.colors\","
		"\"downloadlink1\":"
		"\"https://store.example.test/files/"
		"CommonalitySol.colors\"}]}";
	static const char *const j_ico =
		"{\"status\":\"ok\",\"data\":[{\"id\":2346407,"
		"\"name\":\"Commonality Sol\",\"typeid\":132,"
		"\"downloadname1\":\"commsol-icons.tar.xz\","
		"\"downloadlink1\":"
		"\"https://store.example.test/files/commsol-icons.tar.xz\"}]}";
	static const char *const j_deco =
		"{\"status\":\"ok\",\"data\":[{\"id\":2136529,"
		"\"name\":\"Commonality Sol\",\"typeid\":717,"
		"\"downloadname1\":\"commsol-aurorae.tar.xz\","
		"\"downloadlink1\":"
		"\"https://store.example.test/files/commsol-aurorae.tar.xz\"}"
		"]}";
	struct test_env e;
	char *out = NULL, *err = NULL;
	char *t_lnf, *t_pl, *f_col, *t_ico, *t_deco;
	int pass;

	for (pass = 0; pass < 2; pass++) {
		env_init(&e, tmp, pass ? "fb-name" : "fb-url");
		test_write_textf(e.cfg, "config.json",
		                 "{\"panel\":{\"thickness\":48}}\n");
		test_write_textf(e.data,
		                 "kde/plasma/desktoptheme/breeze/colors",
		                 "[Colors:Window]\n"
		                 "BackgroundNormal=239,240,241\n");

		test_write_textf(
			e.pkg,
			"lnf-bundle/com.example.commonalitysol/metadata.json",
			"{\"KPlugin\":{\"Id\":\"com.example.commonalitysol\","
			"\"Name\":\"Commonality Sol\"}}\n");
		test_write_textf(
			e.pkg,
			"lnf-bundle/com.example.commonalitysol/contents/"
			"defaults",
			"[plasmarc][Theme]\nname=commonalitysol\n"
			"[kdeglobals][General]\nColorScheme=CommonalitySol\n"
			"[kdeglobals][Icons]\nTheme=commonality\n"
			"[kwinrc][org.kde.kdecoration2]\n"
			"theme=__aurorae__svg__commonalitysol\n");
		make_mock_tar(e.tar, "commsol-global.tar.xz", e.pkg,
		              "lnf-bundle");
		t_lnf = pathf("%s/commsol-global.tar.xz", e.tar);

		test_write_textf(e.pkg,
		                 "pl-bundle/commonalitysol/widgets/"
		                 "panel-background.svg",
		                 "<svg/>");
		test_write_textf(
			e.pkg, "pl-bundle/commonalitysol/colors",
			"[Colors:Window]\nBackgroundNormal=178,195,212\n"
			"ForegroundNormal=20,25,30\n");
		make_mock_tar(e.tar, "commsol-plasma.tar.xz", e.pkg,
		              "pl-bundle");
		t_pl = pathf("%s/commsol-plasma.tar.xz", e.tar);

		f_col = pathf("%s/CommonalitySol.colors", e.pkg);
		test_write_text(
			f_col,
			"[Colors:Window]\nBackgroundNormal=178,195,212\n"
			"ForegroundNormal=20,25,30\n"
			"[Colors:Selection]\nBackgroundNormal=90,120,160\n"
			"ForegroundNormal=255,250,240\n");

		test_write_textf(e.pkg,
		                 "ico-bundle/commonality-icons-32/index.theme",
		                 "[Icon Theme]\nName=Commonality\n");
		make_mock_tar(e.tar, "commsol-icons.tar.xz", e.pkg,
		              "ico-bundle");
		t_ico = pathf("%s/commsol-icons.tar.xz", e.tar);

		test_write_textf(e.pkg, "deco-bundle/commonalitysol/close.svg",
		                 "<svg/>");
		make_mock_tar(e.tar, "commsol-aurorae.tar.xz", e.pkg,
		              "deco-bundle");
		t_deco = pathf("%s/commsol-aurorae.tar.xz", e.tar);

		mock_http_reset(e.curl_log, 0);
		mock_http_add("/content/data/2137529?format=json", NULL,
		              j_lnf_id);
		mock_http_add(
			"categories=722x104x112&search=Commonality%20Sol&",
			NULL, j_multi);
		mock_http_add("categories=104&search=commonalitysol&", NULL,
		              j_empty);
		mock_http_add("categories=112&search=CommonalitySol&", NULL,
		              j_empty);
		mock_http_add("categories=132&search=commonality&", NULL,
		              j_empty);
		mock_http_add("categories=717x114&search=commonalitysol&",
		              NULL, j_empty);
		mock_http_add("categories=104&search=Commonality%20Sol&", NULL,
		              j_pl);
		mock_http_add("categories=112&search=Commonality%20Sol&", NULL,
		              j_col);
		mock_http_add("categories=132&search=Commonality%20Sol&", NULL,
		              j_ico);
		mock_http_add("categories=717x114&search=Commonality%20Sol&",
		              NULL, j_deco);
		mock_http_add("/files/commsol-global.tar.xz", t_lnf, NULL);
		mock_http_add("/files/commsol-plasma.tar.xz", t_pl, NULL);
		mock_http_add("/files/CommonalitySol.colors", f_col, NULL);
		mock_http_add("/files/commsol-icons.tar.xz", t_ico, NULL);
		mock_http_add("/files/commsol-aurorae.tar.xz", t_deco, NULL);

		CHECK(run_sw(&e, "MKD_KDE_STORE_URL", base, &out, &err,
		             pass ? "Commonality Sol" :
		                    "https://store.kde.org/p/2137529",
		             "-n", NULL) == 0 &&
		      !*err);
		CHECK(test_is_filef(
			e.data,
			"kde/plasma/desktoptheme/commonalitysol/colors"));
		CHECK(test_is_filef(
			e.data, "kde/color-schemes/CommonalitySol.colors"));
		CHECK(test_is_filef(
			e.data, "kde/icons/commonality-icons-32/index.theme"));
		CHECK(test_is_filef(
			e.data,
			"kde/aurorae/themes/commonalitysol/close.svg"));
		CHECK(file_has(e.calls_log, NULL, "aurorae-export",
		               "commonalitysol", "icon-export icons --icons ",
		               "icons/commonality-icons-32", NULL));
		CHECK(file_has(
			e.cfg,
			pass ? "themes/Commonality-Sol.json" :
			       "themes/com.example.commonalitysol.json",
			"\"lookAndFeel\": \"com.example.commonalitysol\"",
			"\"plasmaTheme\": \"commonalitysol\"",
			"\"colorScheme\": \"CommonalitySol\"",
			"\"iconTheme\": \"commonality\"",
			"\"decoration\":", NULL));

		/* Offline rebuild resolves versioned icon dir via index.theme.
		 */
		mock_http_reset(e.curl_log, 1);
		CHECK(run_sw(&e, "MKD_KDE_STORE_URL", base, &out, &err,
		             "com.example.commonalitysol", "-r", "-n",
		             NULL) == 0 &&
		      !*err);

		free(t_lnf);
		free(t_pl);
		free(f_col);
		free(t_ico);
		free(t_deco);
		env_free(&e);
	}
	free(out);
	free(err);
}

struct loopback_srv {
	int fd;
	volatile int stop;
};

static void *
loopback_thread(void *arg)
{
	struct loopback_srv *s = arg;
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

extern int test_theme_unit(void);

int
main(void)
{
	char tmp[PATH_MAX], *old_tmp = getenv("TMPDIR");

	old_tmp = old_tmp ? copy_string(old_tmp) : NULL;
	test_mkdtemp(tmp, sizeof(tmp), "mkd-theme-c-test");
	test_slug_idempotence_and_tarballs();
	test_status_list_and_vendor(tmp);
	test_export_cache_and_64_reload_algebra(tmp);
	test_breeze_fetch_and_librsvg_hint(tmp);
	test_ocs_disambiguation(tmp);
	test_store_url_install(tmp);
	test_lnf_fallback_subcomponents(tmp);
	test_libcurl_loopback(tmp);
	if (old_tmp) {
		CHECK(setenv("TMPDIR", old_tmp, 1) == 0);
		free(old_tmp);
	} else {
		unsetenv("TMPDIR");
	}
	test_rmtree(tmp);
	CHECK(test_theme_unit() == 0);
	puts("PASS: theme-switch 0-spawn exporters/tar, 2^6 reload algebra, "
	     "slug idempotence, OCS disambiguation and libcurl loopback");
	return 0;
}
