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
		if (mak4_root)
			CHECK(setenv("MAK4_ROOT", mak4_root, 1) == 0);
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
	char *cases[3][4] = {
		{ "mak4", (char *)cmd, "-h", NULL },
		{ "mak4", (char *)cmd, "--help", NULL },
		{ "mak4", "help", (char *)cmd, NULL },
	};
	int i;

	for (i = 0; i < 3; i++)
		check_cli(tmp, 0, 3, cases[i], needle, NULL);
}

int
main(int argc, char **argv)
{
	static const struct {
		const char *cmd, *needle;
	} help_cmds[] = {
		{ "on", "usage: mak4 [-v | --verbose] on\n" },
		{ "off", "usage: mak4 [-v | --verbose] off\n" },
		{ "status", "usage: mak4 [-v | --verbose] status\n" },
		{ "panel", "mak4 panel size [POINTS]" },
		{ "menu-bar", "usage: mak4 menu-bar [on | off | status]\n" },
		{ "dock", "frames-restore" },
		{ "finder", "folder-previews" },
		{ "window-buttons", "starts a session" },
		{ "icon-theme", "verify | list | update" },
		{ "theme", "--decoration" },
		{ "help", "usage: mak4 help [<command>]\n" },
		{ "app-icon", "usage: mak4 app-icon <command>" },
		{ "folder-icon", "usage: mak4 folder-icon <command>" },
	};
	char tmp[PATH_MAX], *text, *path, *out, *err;
	struct vec a = { 0 };
	struct rusage ru;
	size_t i;
	int j;
	struct {
		int argc;
		char *argv[4];
		const char *err;
	} bad[] = {
		{ 3,
		  { "mak4", "menu-bar", "background", NULL },
		  "menu-bar takes on, off or status (see 'mak4 menu-bar "
		  "-h')" },
		{ 3,
		  { "mak4", "panel", "bogus", NULL },
		  "panel takes on, off, status, verify or size (see 'mak4 "
		  "panel -h')" },
		{ 3,
		  { "mak4", "icon-theme", "bogus", NULL },
		  "icon-theme takes on, off, status, verify, list or update "
		  "(see 'mak4 icon-theme -h')" },
		{ 3,
		  { "mak4", "dock", "bogus", NULL },
		  "unknown dock part 'bogus' (see 'mak4 dock -h')" },
		{ 2,
		  { "mak4", "--bogus", NULL },
		  "unknown option '--bogus' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "-V", "extra", NULL },
		  "version takes no arguments (see 'mak4 -h')" },
		{ 2,
		  { "mak4", "build", NULL },
		  "unknown command 'build' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "build", "-h", NULL },
		  "unknown command 'build' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "help", "build", NULL },
		  "unknown command 'build' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "bogus", "-h", NULL },
		  "unknown command 'bogus' (see 'mak4 -h')" },
		{ 3,
		  { "mak4", "help", "bogus", NULL },
		  "unknown command 'bogus' (see 'mak4 -h')" },
	};
	static const struct {
		const char *in, *want;
	} labels[] = {
		{ "finder/folder-previews", "Finder folder previews" },
		{ "dock/background", "Dock background" },
		{ "menu-bar", "Menu bar" },
	};
	char *top_args[4][4] = {
		{ "mak4", "-h", NULL },
		{ "mak4", "--help", NULL },
		{ "mak4", "help", NULL },
		{ "mak4", "--verbose", "-h", NULL },
	};
	struct {
		int want, argc;
		char *argv[5];
		const char *out, *err;
	} misc[] = {
		{ 0,
		  2,
		  { "mak4", "-V", NULL },
		  "mak4 development checkout\n",
		  NULL },
		{ 0,
		  2,
		  { "mak4", "--version", NULL },
		  "mak4 development checkout\n",
		  NULL },
		{ 1, 1, { "mak4", NULL }, NULL, "usage: mak4 " },
		{ 1, 2, { "mak4", "-v", NULL }, NULL, "usage: mak4 " },
		{ 1,
		  2,
		  { "mak4", "app-icon", NULL },
		  NULL,
		  "usage: mak4 app-icon <command>" },
		{ 1,
		  2,
		  { "mak4", "folder-icon", NULL },
		  NULL,
		  "usage: mak4 folder-icon <command>" },
		{ 0,
		  4,
		  { "mak4", "app-icon", "set", "-h", NULL },
		  "usage: mak4 app-icon <command>",
		  NULL },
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
	if (argc == 3 && !strcmp(argv[1], "--version-fixture")) {
		root = argv[2];
		return cmd_version();
	}

	test_mkdtemp(tmp, sizeof(tmp), "mak4-cli");
	for (j = 0; j < 2; j++) {
		pid_t pid = spawn_exec((char *[]){ argv[0],
		                                   j ? "--usage-descendant" :
		                                       "--usage-fixture",
		                                   NULL },
		                       -1, -1);

		CHECK(wait_usage(pid, &ru) == 23 &&
		      ru.ru_maxrss >= 48 * 1024 * 1024);
	}
	root = dock_state = panel_state = menu_bar_state = panel_config =
		settings = tmp;
	argv0 = "mak4-cli-test";
	CHECK(capture3((char *[]){ argv[0], "--version-fixture", tmp, NULL },
	               0, 0, &text) == 0);
	CHECK(!strcmp(text, "mak4 development checkout\n"));
	free(text);
	path = pathf("%s/.build-receipt", tmp);
	CHECK(write_text(path, "abc") == 0);
	CHECK(capture3((char *[]){ argv[0], "--version-fixture", tmp, NULL },
	               0, 0, &text) == 0);
	CHECK(!strcmp(text, "mak4 development checkout\n"));
	free(text);
	free(path);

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

	for (j = 0; j < 4; j++) {
		CHECK(run_cli_captured(tmp, j == 3 ? 3 : 2, top_args[j], &out,
		                       &err) == 0 &&
		      !*err);
		CHECK(strstr(out,
		             "usage: mak4 [-v | --verbose] [-V | "
		             "--version] [-h | --help] <command> [<args>]\n"));
		CHECK(strstr(out, "Desktop lifecycle:") &&
		      strstr(out, "Modules (default verb is status):"));
		CHECK(strstr(out, "Single icons and help:") &&
		      strstr(out, "HALT") && strstr(out, "NATV"));
		CHECK(!strstr(out, "   build            "));
		CHECK(!strstr(out, "overview         Mission Control "
		                   "wallpaper fade runtime\n"));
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
		              (!*err &&
		               (i < 2 ? !strcmp(out, misc[i].out) :
		                        strstr(out, misc[i].out) != NULL)) :
		              (!*out && strstr(err, misc[i].err) != NULL));
		free(out);
		free(err);
	}
	for (i = 0; i < LEN(help_cmds); i++)
		check_subcommand_help(tmp, help_cmds[i].cmd,
		                      help_cmds[i].needle);

	remove_tree(tmp);
	puts("PASS: CLI arguments, capture status, labels and icon state");
	return 0;
}
