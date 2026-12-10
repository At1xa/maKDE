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
			CHECK(setenv("MAK4_ROOT", mak4_root, 1) == 0);
			CHECK(setenv("MAK4_CONFIG_DIR", mak4_root, 1) == 0);
			CHECK(setenv("TMPDIR", mak4_root, 1) == 0);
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
		"Desktop lifecycle:\n"
		"   1                Start panel, Finder, and window buttons\n"
		"   0                Restore modified modules to native "
		"macOS\n"
		"   -s               Show module and native surface state\n"
		"   -t               Switch, list or inspect the active KDE "
		"theme and icons\n"
		"\n"
		"Modules (default verb is -s):\n"
		"   -p               KDE panel replacing Apple's menu bar and "
		"Dock\n"
		"   -m               Standalone KDE top bar replacing Apple's "
		"menu bar\n"
		"   -d               Theme look for Apple's Dock (without "
		"panel)\n"
		"   -f               Finder preferences and live folder "
		"previews\n"
		"   -b               KDE close, minimize and maximize "
		"buttons\n"
		"\n"
		"Options:\n"
		"   -v               Verbose output\n"
		"   -h [<opt>]       Show help for mak4 or an option\n"
		"\n"
		"States: OK active, NATV native, HALT stopped/disabled by "
		"panel, FAIL error.\n"
		"See 'mak4 <opt> -h' or 'man mak4' for details.\n";
	static const struct {
		const char *cmd, *needle;
	} help_cmds[] = {
		{ "1", "usage: mak4 [-v] 1\n" },
		{ "0", "usage: mak4 [-v] 0\n" },
		{ "-s", "usage: mak4 [-v] -s\n" },
		{ "-p", "mak4 -p size [POINTS]" },
		{ "-m", "usage: mak4 -m [1 | 0 | -s]\n" },
		{ "-d", "trash-icon" },
		{ "-f", "folder-previews" },
		{ "-b", "starts a session" },
		{ "-t", "--decoration" },
	};
	char tmp[PATH_MAX], *text, *out, *err;
	struct vec a = { 0 };
	long maxrss = 0;
	size_t i;
	int j;
	struct {
		int argc;
		char *argv[8];
		const char *err;
	} bad[] = {
		{ 3,
		  { "mak4", "-m", "background", NULL },
		  "takes 1, 0 or -s (see 'mak4 -m -h')" },
		{ 3,
		  { "mak4", "-p", "bogus", NULL },
		  "takes 1, 0, -s, size, opacity, blur, noise, contrast, "
		  "floating or location (see 'mak4 -p -h')" },
		{ 3,
		  { "mak4", "-p", "verify", NULL },
		  "takes 1, 0, -s, size, opacity, blur, noise, contrast, "
		  "floating or location (see 'mak4 -p -h')" },
		{ 4,
		  { "mak4", "-p", "size", "19", NULL },
		  "panel size must be an integer from 20 to 256" },
		{ 4,
		  { "mak4", "-p", "size", "257", NULL },
		  "panel size must be an integer from 20 to 256" },
		{ 4,
		  { "mak4", "-p", "opacity", "glass", NULL },
		  "panel opacity must be adaptive, translucent or opaque" },
		{ 4,
		  { "mak4", "-p", "blur", "16", NULL },
		  "panel blur must be 0 to 15 or off" },
		{ 4,
		  { "mak4", "-p", "blur", "-1", NULL },
		  "panel blur must be 0 to 15 or off" },
		{ 4,
		  { "mak4", "-p", "blur", "on", NULL },
		  "panel blur must be 0 to 15 or off" },
		{ 4,
		  { "mak4", "-p", "noise", "15", NULL },
		  "panel noise must be an integer from 0 to 14" },
		{ 4,
		  { "mak4", "-p", "noise", "-1", NULL },
		  "panel noise must be an integer from 0 to 14" },
		{ 4,
		  { "mak4", "-p", "contrast", "2", NULL },
		  "panel contrast takes 1, 0, reset or CONTRAST INTENSITY "
		  "SATURATION" },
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
		{ 4,
		  { "mak4", "-p", "floating", "bogus", NULL },
		  "panel floating must be 1, 0, true or false" },
		{ 4,
		  { "mak4", "-p", "location", "left", NULL },
		  "panel location must be top or bottom" },
		{ 4,
		  { "mak4", "-t", "--icons", "bogus", NULL },
		  "takes 1, 0 or -s (see 'mak4 -t --icons -h')" },
		{ 3,
		  { "mak4", "-d", "bogus", NULL },
		  "'bogus' (see 'mak4 -d -h')" },
		{ 3,
		  { "mak4", "-d", "verify", NULL },
		  "unknown -d part 'verify' (see 'mak4 -d -h')" },
		{ 3,
		  { "mak4", "-d", "test-layout", NULL },
		  "unknown -d part 'test-layout' (see 'mak4 -d -h')" },
		{ 3,
		  { "mak4", "-d", "frames-retire", NULL },
		  "unknown -d part 'frames-retire' (see 'mak4 -d -h')" },
		{ 3,
		  { "mak4", "-d", "frames-restore", NULL },
		  "unknown -d part 'frames-restore' (see 'mak4 -d -h')" },
		{ 2,
		  { "mak4", "-o", NULL },
		  "unknown option '-o' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "-o", "-h", NULL },
		  "unknown option '-o' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "-h", "-o", NULL },
		  "unknown option '-o' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "-h", "--icons", NULL },
		  "unknown option '--icons' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "-h", "--folder", NULL },
		  "unknown option '--folder' (see 'mak4 -h')" },
		{ 2,
		  { "mak4", "--bogus", NULL },
		  "unknown option '--bogus' (see 'mak4 -h')" },
		{ 2,
		  { "mak4", "-V", NULL },
		  "unknown option '-V' (see 'mak4 -h')" },
		{ 2,
		  { "mak4", "--version", NULL },
		  "unknown option '--version' (see 'mak4 -h')" },
		{ 2,
		  { "mak4", "--help", NULL },
		  "unknown option '--help' (see 'mak4 -h')" },
		{ 2,
		  { "mak4", "--verbose", NULL },
		  "unknown option '--verbose' (see 'mak4 -h')" },
		{ 2,
		  { "mak4", "app-icon", NULL },
		  "unknown option 'app-icon' (see 'mak4 -h')" },
		{ 2,
		  { "mak4", "build", NULL },
		  "unknown option 'build' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "build", "-h", NULL },
		  "unknown option 'build' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "-h", "build", NULL },
		  "unknown option 'build' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "bogus", "-h", NULL },
		  "unknown option 'bogus' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "-h", "bogus", NULL },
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
		{ 0,
		  4,
		  { "mak4", "-h", "-t", "--folder", NULL },
		  "usage: mak4 -t --folder [set | restore | -s] [<args>]",
		  NULL },
		{ 0,
		  4,
		  { "mak4", "-t", "--folder", "-h", NULL },
		  "usage: mak4 -t --folder [set | restore | -s] [<args>]",
		  NULL },
		{ 0,
		  5,
		  { "mak4", "-t", "--folder", "set", "-h", NULL },
		  "usage: mak4 -t --folder [set | restore | -s] [<args>]",
		  NULL },
		{ 2,
		  4,
		  { "mak4", "-t", "--folder", "bogus", NULL },
		  NULL,
		  "unknown -t --folder command 'bogus' (see 'mak4 -t --folder "
		  "-h')" },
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
	root = dock_state = panel_state = menu_bar_state = panel_config =
		settings = tmp;
	argv0 = "mak4-cli-test";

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
		char bdir[PATH_MAX], stub[PATH_MAX];
		struct {
			int argc;
			char *argv[8];
			const char *want;
		} psets[] = {
			{ 3,
			  { "mak4", "-p", "opacity", NULL },
			  "ARG:get|opacity\n" },
			{ 4,
			  { "mak4", "-p", "opacity", "translucent", NULL },
			  "ARG:set|opacity|translucent\nPASS: panel opacity "
			  "translucent" },
			{ 4,
			  { "mak4", "-p", "blur", "off", NULL },
			  "ARG:set|blur|0\nPASS: panel blur off" },
			{ 4,
			  { "mak4", "-p", "noise", "3", NULL },
			  "ARG:set|noise|3\nPASS: panel noise 3" },
			{ 4,
			  { "mak4", "-p", "contrast", "reset", NULL },
			  "ARG:set|contrast|reset\nPASS: panel contrast "
			  "reset" },
			{ 6,
			  { "mak4", "-p", "contrast", "0.3", "0.5", "1.9",
			    NULL },
			  "ARG:set|contrast|0.3|0.5|1.9\nPASS: panel contrast "
			  "0.3 0.5 1.9" },
			{ 4,
			  { "mak4", "-p", "size", "64", NULL },
			  "ARG:set|size|64\nPASS: panel size 64 points" },
			{ 3,
			  { "mak4", "-p", "floating", NULL },
			  "ARG:get|floating\n" },
			{ 4,
			  { "mak4", "-p", "floating", "0", NULL },
			  "ARG:set|floating|0\nPASS: panel floating 0" },
			{ 4,
			  { "mak4", "-p", "floating", "1", NULL },
			  "ARG:set|floating|1\nPASS: panel floating 1" },
			{ 3,
			  { "mak4", "-p", "location", NULL },
			  "ARG:get|location\n" },
			{ 4,
			  { "mak4", "-p", "location", "bottom", NULL },
			  "ARG:set|location|bottom\nPASS: panel location "
			  "bottom" },
			{ 4,
			  { "mak4", "-p", "location", "top", NULL },
			  "ARG:set|location|top\nPASS: panel location top" },
		};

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
		for (i = 0; i < LEN(psets); i++)
			check_cli(tmp, 0, psets[i].argc, psets[i].argv,
			          psets[i].want, NULL);
	}

	CHECK(run_cli_captured(tmp, 3, (char *[]){ "mak4", "-d", "-h", NULL },
	                       &out, &err) == 0 &&
	      !*err);
	CHECK(!strstr(out, "verify") && !strstr(out, "test-layout") &&
	      !strstr(out, "frames-retire") && !strstr(out, "frames-restore"));
	free(out);
	free(err);

	remove_tree(tmp);
	puts("PASS: CLI arguments, capture status, labels and icon state");
	return 0;
}
