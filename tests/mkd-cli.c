#include "helpers.h"
#define main mkd_main
#include "../src/mkd.c"
#undef main

static const char *elev_scenario, *elev_trace;

static pid_t
elev_spawn(char *const argv[], int out_fd, int err_fd, const char *chdir_to)
{
	FILE *trace;
	const char *file = argv[0], *call;
	pid_t pid;

	(void)out_fd;
	(void)err_fd;
	(void)chdir_to;
	pid = fork_checked();
	if (pid)
		return pid;
	trace = fopen(elev_trace, "a");
	CHECK(trace);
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
	fprintf(trace, "%s\n", call);
	CHECK(fclose(trace) == 0);
	_exit(strcmp(elev_scenario, call) != 0);
}

static void
check_elev_attempt(const char *mode, const char *expected, int status)
{
	char *text;

	elev_scenario = mode;
	CHECK(mkd_write_text(elev_trace, "") == 0 && elevate_once() == status);
	text = read_text(elev_trace);
	CHECK(text && !strcmp(text, expected));
	free(text);
}

static void
test_elevation(char *tmp)
{
	pid_t (*prev_spawn)(char *const *, int, int, const char *) = spawn_proc;
	char *tpath = pathf("%s/elev-trace", tmp);

	if (geteuid() == 0) {
		free(tpath);
		return;
	}
	root = tmp;
	elev_trace = tpath;
	spawn_proc = elev_spawn;
	CHECK(setenv("MKD_ROOT", tmp, 1) == 0);
	unsetenv("MKD_ROOT_SOCKET");
	unsetenv("MKD_ADMIN_REFUSED");
	check_elev_attempt("broker", "broker\n", 0);
	check_elev_attempt("sudo", "broker\nsudo\n", 0);
	check_elev_attempt("prompt", "broker\nsudo\nprompt\n", 0);
	check_elev_attempt("cancel", "broker\nsudo\nprompt\n", 1);
	CHECK(getenv("MKD_ADMIN_REFUSED"));
	check_elev_attempt("prompt", "", 1);
	unsetenv("MKD_ADMIN_REFUSED");
	check_elev_attempt("broker", "broker\n", 0);
	spawn_proc = prev_spawn;
	elev_trace = NULL;
	unlink(tpath);
	free(tpath);
}

static int
run_cli_captured(const char *mkd_root, int argc, char **argv, char **out,
                 char **err)
{
	int p_out[2], p_err[2], rc;
	pid_t pid;

	CHECK(pipe(p_out) == 0 && pipe(p_err) == 0);
	pid = fork_checked();
	if (!pid) {
		close(p_out[0]);
		close(p_err[0]);
		CHECK(dup2(p_out[1], STDOUT_FILENO) >= 0 &&
		      dup2(p_err[1], STDERR_FILENO) >= 0);
		close(p_out[1]);
		close(p_err[1]);
		if (mkd_root) {
			char data_dir[PATH_MAX], icon_store[PATH_MAX];

			snprintf(data_dir, sizeof(data_dir), "%s/data",
			         mkd_root);
			snprintf(icon_store, sizeof(icon_store),
			         "%s/icon-store", mkd_root);
			CHECK(setenv("MKD_ROOT", mkd_root, 1) == 0);
			CHECK(setenv("MKD_CONFIG_DIR", mkd_root, 1) == 0);
			CHECK(setenv("MKD_DATA_DIR", data_dir, 1) == 0);
			CHECK(setenv("MKD_ICON_STORE", icon_store, 1) == 0);
			CHECK(setenv("TMPDIR", mkd_root, 1) == 0);
			unsetenv("XDG_DATA_HOME");
			unsetenv("XDG_CONFIG_HOME");
			unsetenv("MKD_VENDOR_DIR");
		}
		rc = mkd_main(argc, argv);
		fflush(NULL);
		_exit(rc);
	}
	close(p_out[1]);
	close(p_err[1]);
	*out = read_descriptor(p_out[0], 1);
	*err = read_descriptor(p_err[0], 1);
	close(p_out[0]);
	close(p_err[0]);
	return wait_status(pid);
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
check_subcommand_help(const char *tmp, const char *cmd, const char *needle)
{
	char *cases[2][4] = {
		{ "mkd", (char *)cmd, "-h", NULL },
		{ "mkd", "-h", (char *)cmd, NULL },
	};
	int i;

	for (i = 0; i < 2; i++)
		check_cli(tmp, 0, 3, cases[i], needle, NULL);
}

int
main(int argc, char **argv)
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
		const char *opt, *first;
	} first_words[] = {
		{ "   -s               ", "Status" },
		{ "   -t               ", "Theme" },
		{ "   -p               ", "Panel" },
		{ "   -m               ", "Menu bar" },
		{ "   -d               ", "Dock" },
		{ "   -f               ", "Finder" },
		{ "   -b               ", "Buttons" },
		{ "   -v               ", "Verbose" },
		{ "   -h [CMD...]      ", "Help" },
	};
	char tmp[PATH_MAX], *text, *out, *err;
	struct vec a = { 0 };
	long maxrss = 0;
	size_t i;
	int j, tv = -1;
	static const struct {
		const char *p[2], *vals[12], *err;
	} bad_vals[] = {
		{ { "-m", NULL },
		  { "background", "on", "false", NULL },
		  "takes 1, 0 or -s (see 'mkd -mh')" },
		{ { "-p", NULL },
		  { "bogus", "on", "status", "verify", NULL },
		  "takes 1, 0, -s, size, opacity, blur, noise, contrast, "
		  "floating or location (see 'mkd -ph')" },
		{ { "-p", "size" },
		  { "19", "257", NULL },
		  "panel size must be an integer from 20 to 256" },
		{ { "-p", "opacity" },
		  { "glass", NULL },
		  "panel opacity must be adaptive, translucent or opaque" },
		{ { "-p", "blur" },
		  { "16", "-1", "on", NULL },
		  "panel blur must be an integer from 0 to 15" },
		{ { "-p", "noise" },
		  { "15", "-1", NULL },
		  "panel noise must be an integer from 0 to 14" },
		{ { "-p", "contrast" },
		  { "2", "on", "true", NULL },
		  "panel contrast takes 1, 0, reset or CONTRAST INTENSITY "
		  "SATURATION" },
		{ { "-p", "floating" },
		  { "bogus", "true", "on", NULL },
		  "panel floating must be 1 or 0" },
		{ { "-p", "location" },
		  { "left", NULL },
		  "panel location must be top or bottom" },
		{ { "-t", "-i" },
		  { "bogus", "on", NULL },
		  "takes 1, 0 or -s (see 'mkd -tih')" },
		{ { "-d", NULL },
		  { "bogus", "on", "verify", "test-layout", "frames-retire",
		    NULL },
		  "unknown -d part '%s' (see 'mkd -dh')" },
		{ { "-d", "trash-icon" },
		  { "on", "false", NULL },
		  "dock/trash-icon takes 1, 0 or -s (see 'mkd -dh')" },
		{ { "-f", "preferences" },
		  { "off", NULL },
		  "finder/preferences takes 1, 0 or -s (see 'mkd -fh')" },
		{ { "-b", NULL },
		  { "on", "false", NULL },
		  "-b takes 1, 0 or -s (see 'mkd -bh')" },
		{ { NULL, NULL },
		  { "on", "-o", "--bogus", "-V", "--version", "--help",
		    "--verbose", "app-icon", "build", NULL },
		  "unknown option '%s' (see 'mkd -h')" },
		{ { "-h", NULL },
		  { "-o", "--icons", "--folder", "build", "bogus", NULL },
		  "unknown option '%s' (see 'mkd -h')" },
	};
	struct {
		int argc;
		char *argv[8];
		const char *err;
	} bad[] = {
		{ 5,
		  { "mkd", "-p", "contrast", "0.3", "0.5", NULL },
		  "panel contrast takes 1, 0, reset or CONTRAST INTENSITY "
		  "SATURATION" },
		{ 6,
		  { "mkd", "-p", "contrast", "0.3", "0.5", "11", NULL },
		  "panel contrast values must be numbers from 0 to 10" },
		{ 6,
		  { "mkd", "-p", "contrast", "0.3", "-1", "1.0", NULL },
		  "panel contrast values must be numbers from 0 to 10" },
		{ 6,
		  { "mkd", "-p", "contrast", "0.3", "0.5", "nan", NULL },
		  "panel contrast values must be numbers from 0 to 10" },
		{ 5,
		  { "mkd", "-p", "blur", "5", "extra", NULL },
		  "unexpected argument 'extra'" },
		{ 3,
		  { "mkd", "-o", "-h", NULL },
		  "unknown option '-o' (see 'mkd -h')" },
		{ 4,
		  { "mkd", "-h", "-t", "--folder", NULL },
		  "unknown option '--folder' (see 'mkd -h')" },
		{ 3,
		  { "mkd", "build", "-h", NULL },
		  "unknown option 'build' (see 'mkd -h')" },
		{ 3,
		  { "mkd", "bogus", "-h", NULL },
		  "unknown option 'bogus' (see 'mkd -h')" },
		{ 3,
		  { "mkd", "-pm", "1", NULL },
		  "-p cannot be enabled together with -m or -d" },
		{ 3,
		  { "mkd", "-pd", "1", NULL },
		  "-p cannot be enabled together with -m or -d" },
		{ 4,
		  { "mkd", "-b", "1", "-p", NULL },
		  "-b -p requires a valid PID" },
		{ 5,
		  { "mkd", "-b", "1", "-p", "abc", NULL },
		  "-b -p requires a valid PID" },
		{ 3,
		  { "mkd", "-pn", "1", NULL },
		  "-n is only valid with panel settings" },
		{ 3,
		  { "mkd", "-pn", "size", NULL },
		  "-n is only valid when changing panel settings" },
		{ 5,
		  { "mkd", "-p", "0", "-m", "bogus", NULL },
		  "-m takes 1, 0 or -s" },
	};
	static const struct {
		const char *in, *want;
	} labels[] = {
		{ "finder/folder-previews", "Finder folder previews" },
		{ "dock/background", "Dock background" },
		{ "menu-bar", "Menu bar" },
	};
	char *top_args[3][4] = {
		{ "mkd", "-h", NULL },
		{ "mkd", "-v", "-h", NULL },
		{ "mkd", "-vh", NULL },
	};
	struct {
		int want, argc;
		char *argv[6];
		const char *out, *err;
	} misc[] = {
		{ 2, 1, { "mkd", NULL }, NULL, "usage: mkd " },
		{ 2, 2, { "mkd", "-v", NULL }, NULL, "usage: mkd " },
		{ 0, 2, { "mkd", "-th", NULL }, "usage: mkd [-v] -t ", NULL },
		{ 0,
		  3,
		  { "mkd", "-t", "-h", NULL },
		  "usage: mkd [-v] -t ",
		  NULL },
		{ 0,
		  3,
		  { "mkd", "-h", "-t", NULL },
		  "usage: mkd [-v] -t ",
		  NULL },
		{ 0,
		  4,
		  { "mkd", "-v", "-t", "-h", NULL },
		  "usage: mkd [-v] -t ",
		  NULL },
		{ 0,
		  4,
		  { "mkd", "-t", "-v", "-h", NULL },
		  "usage: mkd [-v] -t ",
		  NULL },
		{ 0,
		  2,
		  { "mkd", "-ph", NULL },
		  "usage: mkd [-v] -p [1 | 0 | -s]",
		  NULL },
		{ 0,
		  4,
		  { "mkd", "-p", "-v", "-h", NULL },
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
		  4,
		  { "mkd", "-h", "-t", "-i", NULL },
		  "usage: mkd [-v] -t -i [1 | 0 | -s] [NAME...]",
		  NULL },
		{ 0,
		  4,
		  { "mkd", "-t", "-i", "-h", NULL },
		  "usage: mkd [-v] -t -i [1 | 0 | -s] [NAME...]",
		  NULL },
		{ 0,
		  5,
		  { "mkd", "-t", "-i", "-v", "-h", NULL },
		  "usage: mkd [-v] -t -i [1 | 0 | -s] [NAME...]",
		  NULL },
		{ 0,
		  3,
		  { "mkd", "-h", "-v", NULL },
		  "usage: mkd -v CMD",
		  NULL },
		{ 2,
		  4,
		  { "mkd", "-t", "--icons", "1", NULL },
		  NULL,
		  "unknown option '--icons'" },
		{ 2,
		  4,
		  { "mkd", "-t", "--list", "extra", NULL },
		  NULL,
		  "unknown option '--list'" },
		{ 2,
		  4,
		  { "mkd", "-t", "-s", "extra", NULL },
		  NULL,
		  "unexpected argument 'extra'" },
		{ 2,
		  4,
		  { "mkd", "-t", "-l", "extra", NULL },
		  NULL,
		  "unexpected argument 'extra'" },
		{ 2,
		  5,
		  { "mkd", "-t", "Foo", "Bar", "-s", NULL },
		  NULL,
		  "unexpected argument '-s'" },
		{ 2,
		  5,
		  { "mkd", "-t", "Foo", "Bar", "--bogus", NULL },
		  NULL,
		  "unknown option '--bogus'" },
	};

	if (strstr(argv[0], "/panel-items")) {
		const char *cmd = argc > 1 ? argv[1] : "";
		int start = !strcmp(cmd, "set") ? 4 : 3;
		printf("ARG:%s", cmd);
		for (j = start; j < argc; j++)
			printf("|%s", argv[j]);
		putchar('\n');
		return 0;
	}
	if (argc > 1 && !strcmp(argv[1], "--usage-fixture")) {
		volatile unsigned char *memory = malloc(4 * 1024 * 1024);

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

	test_mkdtemp(tmp, sizeof(tmp), "mkd-cli");
	for (j = 0; j < 2; j++) {
		pid_t pid = mkd_spawn((char *[]){ argv[0],
		                                  j ? "--usage-descendant" :
		                                      "--usage-fixture",
		                                  NULL },
		                      -1, -1, NULL);

		CHECK(mkd_wait(pid, &maxrss) == 23 &&
		      maxrss >= 3 * 1024 * 1024);
	}
	root = dock_state = panel_state = panel_config = settings = tmp;
	argv0 = "mkd-cli-test";

	{
		static const char *const bad_toggles[] = {
			NULL,  "",   "true", "false", "on", "off",
			"yes", "no", "2",    "01",    " 1"
		};
		CHECK(mkd_parse_toggle("0", &tv) == 1 && tv == 0);
		CHECK(mkd_parse_toggle("1", &tv) == 1 && tv == 1);
		CHECK(mkd_parse_toggle("0", NULL) == 1 &&
		      mkd_parse_toggle("1", NULL) == 1);
		for (i = 0; i < LEN(bad_toggles); i++)
			CHECK(!mkd_parse_toggle(bad_toggles[i], &tv));
	}

	for (i = 0; i < LEN(bad_vals); i++)
		for (j = 0; bad_vals[i].vals[j]; j++) {
			char *av[5] = { "mkd", NULL, NULL, NULL, NULL };
			char em[128];
			int ac = 1;
			if (bad_vals[i].p[0])
				av[ac++] = (char *)bad_vals[i].p[0];
			if (bad_vals[i].p[1])
				av[ac++] = (char *)bad_vals[i].p[1];
			av[ac++] = (char *)bad_vals[i].vals[j];
			snprintf(em, sizeof(em), bad_vals[i].err,
			         bad_vals[i].vals[j]);
			check_cli(tmp, 2, ac, av, NULL, em);
		}
	for (i = 0; i < LEN(bad); i++)
		check_cli(tmp, 2, bad[i].argc, bad[i].argv, NULL, bad[i].err);

	for (j = 0; j < 64; j++) {
		vpush_owned(&a, pathf("%d", j));
		CHECK(a.n == (size_t)j + 1 && vargv(&a)[a.n] == NULL);
	}
	CHECK(!strcmp(a.v[63], "63"));
	vfree(&a);

	for (i = 0; i < LEN(labels); i++) {
		const struct module *m = fm(labels[i].in);
		if (m)
			CHECK(!strcmp(m->tt, labels[i].want));
	}

	CHECK(mkd_capture((char *[]){ argv[0], "--fixture", NULL }, 1, 0,
	                  &text) == 7);
	CHECK(strstr(text, "fixture output\n") &&
	      strstr(text, "fixture error\n"));
	free(text);
	CHECK(mkd_capture((char *[]){ argv[0], "--fixture", NULL }, 0, 1,
	                  &text) == 7);
	CHECK(!strcmp(text, "fixture output\n"));
	free(text);

	for (j = 0; j < (int)LEN(top_args); j++) {
		CHECK(run_cli_captured(tmp, j == 1 ? 3 : 2, top_args[j], &out,
		                       &err) == 0 &&
		      !*err);
		CHECK(!strcmp(out, u_top));
		for (i = 0; i < LEN(first_words); i++) {
			char needle[128];
			snprintf(needle, sizeof(needle), "\n%s%s",
			         first_words[i].opt, first_words[i].first);
			CHECK(strstr(out, needle) != NULL);
		}
		CHECK(!strstr(out, "--folder") && !strstr(out, "BACKUP_DIR"));
		CHECK(!strstr(out, "overview") && !strstr(out, "-o"));
		CHECK(!strstr(out, "-V"));
		free(out);
		free(err);
	}

	/* Bundled multi-command help: -pmdh prints -p, -m and -d help. */
	CHECK(run_cli_captured(tmp, 2, (char *[]){ "mkd", "-pmdh", NULL },
	                       &out, &err) == 0 &&
	      !*err);
	CHECK(strstr(out, "usage: mkd [-v] -p") &&
	      strstr(out, "usage: mkd [-v] -m") &&
	      strstr(out, "usage: mkd [-v] -d"));
	free(out);
	free(err);

	for (i = 0; i < LEN(misc); i++) {
		int rc = run_cli_captured(tmp, misc[i].argc, misc[i].argv,
		                          &out, &err);
		CHECKF(rc == misc[i].want, "misc[%zu] rc=%d want=%d err='%s'",
		       i, rc, misc[i].want, err ? err : "");
		CHECK(misc[i].out ?
		              (!*err && strstr(out, misc[i].out) != NULL) :
		              (!*out && strstr(err, misc[i].err) != NULL));
		free(out);
		free(err);
	}
	for (i = 0; i < LEN(help_cmds); i++)
		check_subcommand_help(tmp, help_cmds[i].cmd,
		                      help_cmds[i].needle);

	CHECK(run_cli_captured(tmp, 3, (char *[]){ "mkd", "-t", "-h", NULL },
	                       &out, &err) == 0 &&
	      !*err);
	CHECK(strstr(out, "-i [1|0|-s]") && strstr(out, "-a COLOR") &&
	      strstr(out, "-d DECO") && strstr(out, "-l") &&
	      !strstr(out, "--icons") && !strstr(out, "--folder"));
	free(out);
	free(err);

	{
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
		char bdir[PATH_MAX], stub[PATH_MAX], binary[PATH_MAX],
			want[128];

		CHECK(realpath(argv[0], binary) != NULL);
		snprintf(bdir, sizeof(bdir), "%s/build", tmp);
		mkdir_p(bdir);
		snprintf(stub, sizeof(stub), "%s/panel-items", bdir);
		CHECK(symlink(binary, stub) == 0);
		for (i = 0; i < LEN(psets); i++) {
			const char *k = psets[i][0], *v1 = psets[i][1],
				   *v2 = psets[i][2], *v3 = psets[i][3];
			char *av[7] = { "mkd",      "-p",       (char *)k,
			                (char *)v1, (char *)v2, (char *)v3,
			                NULL };
			int ac = !v1 ? 3 : (!v2 ? 4 : 6);

			if (!v1)
				snprintf(want, sizeof(want), "ARG:get|%s\n",
				         k);
			else if (!v2)
				snprintf(want, sizeof(want),
				         "ARG:set|%s|%s\nPASS: panel %s %s%s",
				         k, v1, k, v1,
				         !strcmp(k, "size") ? " points" : "");
			else
				snprintf(want, sizeof(want),
				         "ARG:set|%s|%s|%s|%s\nPASS: panel %s "
				         "%s %s %s",
				         k, v1, v2, v3, k, v1, v2, v3);
			check_cli(tmp, 0, ac, av, want, NULL);
		}
		/* Multi-setting -p in a single call (one set invocation). */
		check_cli(tmp, 0, 8,
		          (char *[]){ "mkd", "-p", "size", "64", "blur", "0",
		                      "location", "bottom", NULL },
		          "ARG:set|size|64|blur|0|location|bottom\n"
		          "PASS: panel size 64 points, blur 0, location "
		          "bottom",
		          NULL);
		/* Multi-get -p in a single call. */
		check_cli(tmp, 0, 4,
		          (char *[]){ "mkd", "-p", "size", "blur", NULL },
		          "ARG:get|size\nARG:get|blur\n", NULL);
		/* -pn skips reload cleanly. */
		check_cli(tmp, 0, 4,
		          (char *[]){ "mkd", "-pn", "blur", "3", NULL },
		          "ARG:set|blur|3\nPASS: panel blur 3", NULL);
	}

	/* Icon theme restore with no themed icons reports native unchanged. */
	check_cli(tmp, 0, 3, (char *[]){ "mkd", "-ti", "0", NULL },
	          "NATV: Icon theme is already native (unchanged).", NULL);
	check_cli(tmp, 0, 4, (char *[]){ "mkd", "-t", "-i", "0", NULL },
	          "NATV: Icon theme is already native (unchanged).", NULL);

	test_elevation(tmp);

	mkd_remove_tree(tmp, 0);
	puts("PASS: CLI arguments, bundling, chaining, capture status, labels, "
	     "elevation and icon state");
	return 0;
}
