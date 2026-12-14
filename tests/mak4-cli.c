#include "helpers.h"
#define main mak4_main
#include "../src/mak4.c"
#undef main

static int
run_cli_captured(const char *mak4_root, int argc, char **argv, char **out,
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
		if (mak4_root) {
			char data_dir[PATH_MAX], icon_store[PATH_MAX];

			snprintf(data_dir, sizeof(data_dir), "%s/data",
			         mak4_root);
			snprintf(icon_store, sizeof(icon_store),
			         "%s/icon-store", mak4_root);
			CHECK(setenv("MAK4_ROOT", mak4_root, 1) == 0);
			CHECK(setenv("MAK4_CONFIG_DIR", mak4_root, 1) == 0);
			CHECK(setenv("MAK4_DATA_DIR", data_dir, 1) == 0);
			CHECK(setenv("MAK4_ICON_STORE", icon_store, 1) == 0);
			CHECK(setenv("TMPDIR", mak4_root, 1) == 0);
			unsetenv("XDG_DATA_HOME");
			unsetenv("XDG_CONFIG_HOME");
			unsetenv("MAK4_VENDOR_DIR");
		}
		rc = mak4_main(argc, argv);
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

	CHECK(run_cli_captured(tmp, argc, argv, &out, &err) == want);
	CHECK(want_out ? strstr(out, want_out) != NULL : !*out);
	CHECK(want_err ? strstr(err, want_err) != NULL : !*err);
	free(out);
	free(err);
}

static void
check_subcommand_help(const char *tmp, const char *cmd, const char *needle)
{
	char *cases[2][4] = {
		{ "mak4", (char *)cmd, "-h", NULL },
		{ "mak4", "-h", (char *)cmd, NULL },
	};
	int i;

	for (i = 0; i < 2; i++)
		check_cli(tmp, 0, 3, cases[i], needle, NULL);
}

int
main(int argc, char **argv)
{
	static const char top_usage[] =
		"usage: mak4 [-v] [-h [<opt>]] <command> [<args>]\n"
		"\n"
		"Desktop:\n"
		"   1                Start saved modules\n"
		"   0                Stop modules and restore native macOS\n"
		"   -s               Status of modules and native surfaces\n"
		"   -t               Theme: show, list or switch the KDE "
		"theme\n"
		"\n"
		"Modules (1, 0 or -s; default -s):\n"
		"   -p               Panel: KDE panel in place of menu bar "
		"and "
		"Dock\n"
		"   -m               Menu bar: theme Apple's menu bar\n"
		"   -d               Dock: theme Apple's Dock\n"
		"   -f               Finder: preferences and folder previews\n"
		"   -b               Buttons: KDE window buttons\n"
		"\n"
		"Options:\n"
		"   -v               Verbose output\n"
		"   -h [<opt>]       Help for mak4 or <opt>\n"
		"\n"
		"States: OK active, NATV native, HALT stopped by panel, FAIL "
		"error.\n"
		"See 'mak4 <opt> -h' or 'man mak4'.\n";
	static const struct {
		const char *cmd, *needle;
	} help_cmds[] = {
		{ "1", "usage: mak4 [-v] 1\n" },
		{ "0", "usage: mak4 [-v] 0\n" },
		{ "-s", "usage: mak4 [-v] -s\n" },
		{ "-p", "location [VALUE]" },
		{ "-m", "Applies the theme to Apple's menu bar." },
		{ "-d", "trash-icon" },
		{ "-f", "folder-previews" },
		{ "-b", "KDE window buttons until logout." },
		{ "-t", "--decoration" },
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
		{ "   -h [<opt>]       ", "Help" },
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
		  { "background", "on", "off", "true", "false", NULL },
		  "takes 1, 0 or -s (see 'mak4 -m -h')" },
		{ { "-p", NULL },
		  { "bogus", "on", "off", "status", "true", "verify", NULL },
		  "takes 1, 0, -s, size, opacity, blur, noise, contrast, "
		  "floating or location (see 'mak4 -p -h')" },
		{ { "-p", "size" },
		  { "19", "257", NULL },
		  "panel size must be an integer from 20 to 256" },
		{ { "-p", "opacity" },
		  { "glass", NULL },
		  "panel opacity must be adaptive, translucent or opaque" },
		{ { "-p", "blur" },
		  { "16", "-1", "on", "off", NULL },
		  "panel blur must be an integer from 0 to 15" },
		{ { "-p", "noise" },
		  { "15", "-1", NULL },
		  "panel noise must be an integer from 0 to 14" },
		{ { "-p", "contrast" },
		  { "2", "on", "off", "true", NULL },
		  "panel contrast takes 1, 0, reset or CONTRAST INTENSITY "
		  "SATURATION" },
		{ { "-p", "floating" },
		  { "bogus", "true", "false", "on", "off", "yes", "no", NULL },
		  "panel floating must be 1 or 0" },
		{ { "-p", "location" },
		  { "left", NULL },
		  "panel location must be top or bottom" },
		{ { "-t", "--icons" },
		  { "bogus", "on", "true", NULL },
		  "takes 1, 0 or -s (see 'mak4 -t --icons -h')" },
		{ { "-d", NULL },
		  { "bogus", "on", "true", "verify", "test-layout",
		    "frames-retire", "frames-restore", NULL },
		  "unknown -d part '%s' (see 'mak4 -d -h')" },
		{ { "-d", "trash-icon" },
		  { "on", "false", "yes", NULL },
		  "dock/trash-icon takes 1, 0 or -s (see 'mak4 -d -h')" },
		{ { "-f", "preferences" },
		  { "off", NULL },
		  "finder/preferences takes 1, 0 or -s (see 'mak4 -f -h')" },
		{ { "-b", NULL },
		  { "on", "false", NULL },
		  "-b takes 1, 0 or -s (see 'mak4 -b -h')" },
		{ { NULL, NULL },
		  { "on", "off", "true", "-o", "--bogus", "-V", "--version",
		    "--help", "--verbose", "app-icon", "build", NULL },
		  "unknown option '%s' (see 'mak4 -h')" },
		{ { "-h", NULL },
		  { "-o", "--icons", "--folder", "build", "bogus", NULL },
		  "unknown option '%s' (see 'mak4 -h')" },
	};
	struct {
		int argc;
		char *argv[8];
		const char *err;
	} bad[] = {
		{ 5,
		  { "mak4", "-p", "contrast", "0.3", "0.5", NULL },
		  "panel contrast takes 1, 0, reset or CONTRAST INTENSITY "
		  "SATURATION" },
		{ 6,
		  { "mak4", "-p", "contrast", "0.3", "0.5", "11", NULL },
		  "panel contrast values must be numbers from 0 to 10" },
		{ 6,
		  { "mak4", "-p", "contrast", "0.3", "-1", "1.0", NULL },
		  "panel contrast values must be numbers from 0 to 10" },
		{ 6,
		  { "mak4", "-p", "contrast", "0.3", "0.5", "nan", NULL },
		  "panel contrast values must be numbers from 0 to 10" },
		{ 3,
		  { "mak4", "-o", "-h", NULL },
		  "unknown option '-o' (see 'mak4 -h')" },
		{ 4,
		  { "mak4", "-h", "-t", "--folder", NULL },
		  "-h takes at most one option (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "build", "-h", NULL },
		  "unknown option 'build' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "bogus", "-h", NULL },
		  "unknown option 'bogus' (see 'mak4 -h')" },
	};
	static const struct {
		const char *in, *want;
	} labels[] = {
		{ "finder/folder-previews", "Finder folder previews" },
		{ "dock/background", "Dock background" },
		{ "menu-bar", "Menu bar" },
	};
	char *top_args[3][4] = {
		{ "mak4", "-h", NULL },
		{ "mak4", "-v", "-h", NULL },
		{ "mak4", "-h", "-v", NULL },
	};
	struct {
		int want, argc;
		char *argv[6];
		const char *out, *err;
	} misc[] = {
		{ 1, 1, { "mak4", NULL }, NULL, "usage: mak4 " },
		{ 1, 2, { "mak4", "-v", NULL }, NULL, "usage: mak4 " },
		{ 0,
		  3,
		  { "mak4", "-t", "-h", NULL },
		  "usage: mak4 -t [-v] [-s | --list | <name>]",
		  NULL },
		{ 0,
		  3,
		  { "mak4", "-h", "-t", NULL },
		  "usage: mak4 -t [-v] [-s | --list | <name>]",
		  NULL },
		{ 0,
		  4,
		  { "mak4", "-v", "-t", "-h", NULL },
		  "usage: mak4 -t [-v] [-s | --list | <name>]",
		  NULL },
		{ 0,
		  4,
		  { "mak4", "-t", "-v", "-h", NULL },
		  "usage: mak4 -t [-v] [-s | --list | <name>]",
		  NULL },
		{ 0,
		  4,
		  { "mak4", "-p", "-v", "-h", NULL },
		  "usage: mak4 [-v] -p [1 | 0 | -s]",
		  NULL },
		{ 0,
		  4,
		  { "mak4", "-h", "-t", "--icons", NULL },
		  "usage: mak4 -t --icons [1 | 0 | -s] [NAME...]",
		  NULL },
		{ 0,
		  4,
		  { "mak4", "-t", "--icons", "-h", NULL },
		  "usage: mak4 -t --icons [1 | 0 | -s] [NAME...]",
		  NULL },
		{ 0,
		  5,
		  { "mak4", "-t", "--icons", "-v", "-h", NULL },
		  "usage: mak4 -t --icons [1 | 0 | -s] [NAME...]",
		  NULL },
		{ 2,
		  4,
		  { "mak4", "-t", "--folder", "-h", NULL },
		  NULL,
		  "unknown option '--folder'" },
		{ 2,
		  4,
		  { "mak4", "-t", "--folder", "bogus", NULL },
		  NULL,
		  "unknown option '--folder'" },
		{ 2,
		  4,
		  { "mak4", "-t", "-s", "extra", NULL },
		  NULL,
		  "unexpected argument 'extra'" },
		{ 2,
		  4,
		  { "mak4", "-t", "--list", "extra", NULL },
		  NULL,
		  "unexpected argument 'extra'" },
		{ 2,
		  5,
		  { "mak4", "-t", "Foo", "Bar", "-s", NULL },
		  NULL,
		  "unexpected argument '-s'" },
		{ 2,
		  5,
		  { "mak4", "-t", "Foo", "Bar", "--bogus", NULL },
		  NULL,
		  "unknown option '--bogus'" },
	};

	if (argc > 1 && !strcmp(argv[1], "--usage-fixture")) {
		volatile unsigned char *memory = malloc(64 * 1024 * 1024);

		CHECK(memory);
		for (j = 0; j < 64 * 1024 * 1024; j += 4096)
			memory[j] = (unsigned char)j;
		return 23;
	}
	if (argc > 1 && !strcmp(argv[1], "--usage-descendant"))
		return wait_status(spawn_exec(
			(char *[]){ argv[0], "--usage-fixture", NULL }, -1,
			-1));
	if (argc > 1 && !strcmp(argv[1], "--fixture")) {
		fputs("fixture output\n", stdout);
		fputs("fixture error\n", stderr);
		return 7;
	}

	test_mkdtemp(tmp, sizeof(tmp), "mak4-cli");
	for (j = 0; j < 2; j++) {
		pid_t pid = spawn_exec((char *[]){ argv[0],
		                                   j ? "--usage-descendant" :
		                                       "--usage-fixture",
		                                   NULL },
		                       -1, -1);

		CHECK(mak4_wait(pid, &maxrss) == 23 &&
		      maxrss >= 48 * 1024 * 1024);
	}
	root = dock_state = panel_state = panel_config = settings = tmp;
	argv0 = "mak4-cli-test";

	{
		static const char *const bad_toggles[] = {
			NULL,  "",   "true", "false", "on", "off",
			"yes", "no", "2",    "01",    " 1"
		};
		CHECK(mak4_parse_toggle("0", &tv) == 1 && tv == 0);
		CHECK(mak4_parse_toggle("1", &tv) == 1 && tv == 1);
		CHECK(mak4_parse_toggle("0", NULL) == 1 &&
		      mak4_parse_toggle("1", NULL) == 1);
		for (i = 0; i < LEN(bad_toggles); i++)
			CHECK(!mak4_parse_toggle(bad_toggles[i], &tv));
	}

	for (i = 0; i < LEN(bad_vals); i++)
		for (j = 0; bad_vals[i].vals[j]; j++) {
			char *av[5] = { "mak4", NULL, NULL, NULL, NULL };
			char em[128];
			int ac = 1;
			if (bad_vals[i].p[0])
				av[ac++] = (char *)bad_vals[i].p[0];
			if (bad_vals[i].p[1])
				av[ac++] = (char *)bad_vals[i].p[1];
			av[ac++] = (char *)bad_vals[i].vals[j];
			snprintf(em, sizeof(em), bad_vals[i].err,
			         bad_vals[i].vals[j]);
			check_cli(tmp, 1, ac, av, NULL, em);
		}
	for (i = 0; i < LEN(bad); i++)
		check_cli(tmp, 1, bad[i].argc, bad[i].argv, NULL, bad[i].err);

	for (j = 0; j < 64; j++) {
		vpush_owned(&a, pathf("%d", j));
		CHECK(a.n == (size_t)j + 1 && vargv(&a)[a.n] == NULL);
	}
	CHECK(!strcmp(a.v[63], "63"));
	vfree(&a);

	for (i = 0; i < LEN(labels); i++) {
		text = title(labels[i].in);
		CHECK(!strcmp(text, labels[i].want));
		free(text);
	}

	CHECK(capture3((char *[]){ argv[0], "--fixture", NULL }, 1, 0,
	               &text) == 7);
	CHECK(strstr(text, "fixture output\n") &&
	      strstr(text, "fixture error\n"));
	free(text);
	CHECK(capture3((char *[]){ argv[0], "--fixture", NULL }, 0, 1,
	               &text) == 7);
	CHECK(!strcmp(text, "fixture output\n"));
	free(text);

	for (j = 0; j < (int)LEN(top_args); j++) {
		CHECK(run_cli_captured(tmp, j ? 3 : 2, top_args[j], &out,
		                       &err) == 0 &&
		      !*err);
		CHECK(!strcmp(out, top_usage));
		for (i = 0; i < LEN(first_words); i++) {
			char needle[128];
			snprintf(needle, sizeof(needle), "\n%s%s",
			         first_words[i].opt, first_words[i].first);
			CHECK(strstr(out, needle) != NULL);
		}
		CHECK(!strstr(out, "--folder") && !strstr(out, "BACKUP_DIR"));
		CHECK(!strstr(out, "overview") && !strstr(out, "-o"));
		CHECK(!strstr(out, "   build            "));
		CHECK(!strstr(out, "   app-icon         "));
		CHECK(!strstr(out, "test-layout") &&
		      !strstr(out, "frames-retire") &&
		      !strstr(out, "menu-bar extras"));
		free(out);
		free(err);
	}

	for (i = 0; i < LEN(misc); i++) {
		CHECK(run_cli_captured(tmp, misc[i].argc, misc[i].argv, &out,
		                       &err) == misc[i].want);
		CHECK(misc[i].out ?
		              (!*err && strstr(out, misc[i].out) != NULL) :
		              (!*out && strstr(err, misc[i].err) != NULL));
		free(out);
		free(err);
	}
	for (i = 0; i < LEN(help_cmds); i++)
		check_subcommand_help(tmp, help_cmds[i].cmd,
		                      help_cmds[i].needle);

	CHECK(run_cli_captured(tmp, 3, (char *[]){ "mak4", "-t", "-h", NULL },
	                       &out, &err) == 0 &&
	      !*err);
	CHECK(strstr(out, "--icons") && !strstr(out, "--folder") &&
	      !strstr(out, "BACKUP_DIR"));
	free(out);
	free(err);

	CHECK(run_cli_captured(tmp, 3, (char *[]){ "mak4", "-p", "-h", NULL },
	                       &out, &err) == 0 &&
	      !*err);
	CHECK(!strstr(out, "verify") && strstr(out, "opacity") &&
	      strstr(out, "blur") && strstr(out, "noise") &&
	      strstr(out, "contrast") && strstr(out, "floating") &&
	      strstr(out, "location"));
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
		char bdir[PATH_MAX], stub[PATH_MAX], want[128];

		snprintf(bdir, sizeof(bdir), "%s/build", tmp);
		mkdir_p(bdir);
		snprintf(stub, sizeof(stub), "%s/panel-items", bdir);
		CHECK(mak4_write_text(stub,
		                      "#!/usr/bin/env luajit\n"
		                      "local cmd = arg[1]\n"
		                      "local start = cmd == 'set' and 4 or 3\n"
		                      "io.write('ARG:' .. (cmd or ''))\n"
		                      "for i = start, #arg do\n"
		                      "  io.write('|' .. arg[i])\n"
		                      "end\n"
		                      "io.write('\\n')\n") == 0);
		CHECK(chmod(stub, 0755) == 0);
		for (i = 0; i < LEN(psets); i++) {
			const char *k = psets[i][0], *v1 = psets[i][1],
				   *v2 = psets[i][2], *v3 = psets[i][3];
			char *av[7] = { "mak4",     "-p",       (char *)k,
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
	}

	CHECK(run_cli_captured(tmp, 3, (char *[]){ "mak4", "-d", "-h", NULL },
	                       &out, &err) == 0 &&
	      !*err);
	CHECK(!strstr(out, "verify") && !strstr(out, "test-layout") &&
	      !strstr(out, "frames-retire") && !strstr(out, "frames-restore"));
	free(out);
	free(err);

	/* Icon theme restore with no themed icons reports native unchanged. */
	check_cli(tmp, 0, 4, (char *[]){ "mak4", "-t", "--icons", "0", NULL },
	          "NATV: Icon theme is already native (unchanged).", NULL);

	remove_tree(tmp);
	puts("PASS: CLI arguments, capture status, labels and icon state");
	return 0;
}
