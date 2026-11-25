#include "helpers.h"
#define main mak4_main
#include "../src/mak4.c"
#undef main

static int
run_cli_captured(const char *mak4_root, int built, int argc, char **argv,
                 char **out, char **err)
{
	int p_out[2], p_err[2];
	pid_t pid;

	CHECK(pipe(p_out) == 0 && pipe(p_err) == 0);
	pid = fork_checked();
	if (!pid) {
		int rc;

		close(p_out[0]);
		close(p_err[0]);
		CHECK(dup2(p_out[1], STDOUT_FILENO) >= 0);
		CHECK(dup2(p_err[1], STDERR_FILENO) >= 0);
		close(p_out[1]);
		close(p_err[1]);
		if (mak4_root)
			CHECK(setenv("MAK4_ROOT", mak4_root, 1) == 0);
		if (built)
			CHECK(setenv("MAK4_BUILT", "1", 1) == 0);
		else
			unsetenv("MAK4_BUILT");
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
check_subcommand_help(const char *tmp, const char *cmd, const char *needle)
{
	char *out, *err;
	char *h_short[] = { "mak4", (char *)cmd, "-h", NULL };
	char *h_long[] = { "mak4", (char *)cmd, "--help", NULL };
	char *h_cmd[] = { "mak4", "help", (char *)cmd, NULL };

	CHECK(run_cli_captured(tmp, 0, 3, h_short, &out, &err) == 0);
	CHECK(!*err && strstr(out, needle));
	free(out);
	free(err);

	CHECK(run_cli_captured(tmp, 0, 3, h_long, &out, &err) == 0);
	CHECK(!*err && strstr(out, needle));
	free(out);
	free(err);

	CHECK(run_cli_captured(tmp, 0, 3, h_cmd, &out, &err) == 0);
	CHECK(!*err && strstr(out, needle));
	free(out);
	free(err);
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
		{ "build", "usage: mak4 build\n" },
		{ "panel", "mak4 panel try [SECONDS]" },
		{ "overview", "usage: mak4 overview [on | off | status]\n" },
		{ "menu-bar", "usage: mak4 menu-bar [on | off | status]\n" },
		{ "dock", "frames-restore" },
		{ "finder", "folder-previews" },
		{ "window-buttons", "--pid PID" },
		{ "icon-theme", "verify | list | update" },
		{ "help", "usage: mak4 help [<command>]\n" },
		{ "app-icon", "usage: mak4 app-icon <command>" },
		{ "folder-icon", "usage: mak4 folder-icon <command>" },
	};
	char tmp[PATH_MAX];
	char *text, *path, *out, *err;
	struct vec a = { 0 };
	pid_t pid;
	int i;
	struct rusage ru;

	if (argc > 1 && !strcmp(argv[1], "--usage-fixture")) {
		volatile unsigned char *memory = malloc(64 * 1024 * 1024);

		CHECK(memory);
		for (i = 0; i < 64 * 1024 * 1024; i += 4096)
			memory[i] = (unsigned char)i;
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
	for (i = 0; i < 2; i++) {
		pid = spawn_exec((char *[]){ argv[0],
		                             i ? "--usage-descendant" :
		                                 "--usage-fixture",
		                             NULL },
		                 -1, -1);
		CHECK(wait_usage(pid, &ru) == 23);
		CHECK(ru.ru_maxrss >= 48 * 1024 * 1024);
	}
	root = dock_state = panel_state = menu_bar_state = overview_state =
		tmp;
	panel_config = settings = tmp;
	argv0 = "mak4-cli-test";
	CHECK(setenv("MAK4_BUILT", "1", 1) == 0);
	CHECK(capture3((char *[]){ argv[0], "--version-fixture", tmp, NULL },
	               0, 0, &text) == 0);
	CHECK(!strcmp(text, "mak4 development checkout\n"));
	free(text);
	path = pathf("%s/.build-receipt", tmp);
	CHECK(write_text(path, "abc") == 0);
	CHECK(capture3((char *[]){ argv[0], "--version-fixture", tmp, NULL },
	               0, 0, &text) == 0);
	CHECK(!strcmp(text, "mak4 ba7816bf8f01\n"));
	free(text);
	free(path);

	{
		char *bad_mb[] = { "mak4", "menu-bar", "background", NULL };
		char *bad_panel[] = { "mak4", "panel", "bogus", NULL };
		char *bad_icon[] = { "mak4", "icon-theme", "bogus", NULL };
		char *bad_dock[] = { "mak4", "dock", "bogus", NULL };
		char *bad_opt[] = { "mak4", "--bogus", NULL };
		char *bad_ver[] = { "mak4", "-V", "extra", NULL };
		char *bad_cmd_h[] = { "mak4", "bogus", "-h", NULL };
		char *bad_help[] = { "mak4", "help", "bogus", NULL };

		CHECK(run_cli_captured(tmp, 1, 3, bad_mb, &out, &err) == 1);
		CHECK(!*out &&
		      strstr(err,
		             "menu-bar takes on, off or status (see 'mak4 "
		             "menu-bar -h')"));
		free(out);
		free(err);

		CHECK(run_cli_captured(tmp, 1, 3, bad_panel, &out, &err) == 1);
		CHECK(!*out &&
		      strstr(err,
		             "panel takes on, off, status, verify, size or "
		             "try (see 'mak4 panel -h')"));
		free(out);
		free(err);

		CHECK(run_cli_captured(tmp, 1, 3, bad_icon, &out, &err) == 1);
		CHECK(!*out &&
		      strstr(err,
		             "icon-theme takes on, off, status, verify, list "
		             "or update (see 'mak4 icon-theme -h')"));
		free(out);
		free(err);

		CHECK(run_cli_captured(tmp, 1, 3, bad_dock, &out, &err) == 1);
		CHECK(!*out &&
		      strstr(err, "unknown dock part 'bogus' (see 'mak4 dock "
		                  "-h')"));
		free(out);
		free(err);

		CHECK(run_cli_captured(tmp, 1, 2, bad_opt, &out, &err) == 1);
		CHECK(!*out &&
		      strstr(err, "unknown option '--bogus' (see 'mak4 -h')"));
		free(out);
		free(err);

		CHECK(run_cli_captured(tmp, 1, 3, bad_ver, &out, &err) == 1);
		CHECK(!*out &&
		      strstr(err,
		             "version takes no arguments (see 'mak4 -h')"));
		free(out);
		free(err);

		CHECK(run_cli_captured(tmp, 1, 3, bad_cmd_h, &out, &err) == 1);
		CHECK(!*out &&
		      strstr(err, "unknown command 'bogus' (see 'mak4 -h')"));
		free(out);
		free(err);

		CHECK(run_cli_captured(tmp, 1, 3, bad_help, &out, &err) == 1);
		CHECK(!*out &&
		      strstr(err, "unknown command 'bogus' (see 'mak4 -h')"));
		free(out);
		free(err);
	}

	for (i = 0; i < 64; i++) {
		vpush_owned(&a, pathf("%d", i));
		CHECK(a.n == (size_t)i + 1 && vargv(&a)[a.n] == NULL);
	}
	CHECK(!strcmp(a.v[63], "63"));
	vfree(&a);
	{
		static const struct {
			const char *in, *want;
			int xml;
		} labels[] = {
			{ "finder/folder-previews", "Finder folder previews",
			  0 },
			{ "/tmp/A&B/<apps>", "/tmp/A&amp;B/&lt;apps&gt;", 1 },
			{ "dock/background", "Dock background", 0 },
			{ "menu-bar", "Menu bar", 0 },
		};
		for (i = 0; i < (int)LEN(labels); i++) {
			text = labels[i].xml ? xml_text(labels[i].in) :
			                       title(labels[i].in);
			CHECK(!strcmp(text, labels[i].want));
			free(text);
		}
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

	{
		char *h_short[] = { "mak4", "-h", NULL };
		char *h_long[] = { "mak4", "--help", NULL };
		char *h_bare[] = { "mak4", "help", NULL };
		char *h_verb[] = { "mak4", "--verbose", "-h", NULL };
		char *v_short[] = { "mak4", "-V", NULL };
		char *v_long[] = { "mak4", "--version", NULL };
		char *no_args[] = { "mak4", NULL };
		char *only_v[] = { "mak4", "-v", NULL };
		char *app_bare[] = { "mak4", "app-icon", NULL };
		char *folder_bare[] = { "mak4", "folder-icon", NULL };
		char *app_set_h[] = { "mak4", "app-icon", "set", "-h", NULL };
		char *const top_cases[] = { "h_short", "h_long", "h_bare",
		                            "h_verb" };
		char **top_args[] = { h_short, h_long, h_bare, h_verb };

		for (i = 0; i < (int)LEN(top_cases); i++) {
			CHECK(run_cli_captured(tmp, 0, i == 3 ? 3 : 2,
			                       top_args[i], &out, &err) == 0);
			CHECK(!*err);
			CHECK(strstr(out, "usage: mak4 [-v | --verbose] "
			                  "[-V | --version] [-h | --help] "
			                  "<command> [<args>]\n"));
			CHECK(strstr(out, "Desktop lifecycle:"));
			CHECK(strstr(out,
			             "Modules (default verb is status):"));
			CHECK(strstr(out, "Single icons and help:"));
			CHECK(strstr(out, "HALT") && strstr(out, "NATV"));
			CHECK(strstr(out, "overview         Mission Control "
			                  "wallpaper fade runtime\n"));
			CHECK(!strstr(out, "test-layout"));
			CHECK(!strstr(out, "frames-retire"));
			CHECK(!strstr(out, "menu-bar extras"));
			free(out);
			free(err);
		}

		CHECK(run_cli_captured(tmp, 0, 2, v_short, &out, &err) == 0);
		CHECK(!*err && !strcmp(out, "mak4 ba7816bf8f01\n"));
		free(out);
		free(err);

		CHECK(run_cli_captured(tmp, 0, 2, v_long, &out, &err) == 0);
		CHECK(!*err && !strcmp(out, "mak4 ba7816bf8f01\n"));
		free(out);
		free(err);

		CHECK(run_cli_captured(tmp, 0, 1, no_args, &out, &err) == 1);
		CHECK(!*out && strstr(err, "usage: mak4 "));
		free(out);
		free(err);

		CHECK(run_cli_captured(tmp, 0, 2, only_v, &out, &err) == 1);
		CHECK(!*out && strstr(err, "usage: mak4 "));
		free(out);
		free(err);

		for (i = 0; i < (int)LEN(help_cmds); i++)
			check_subcommand_help(tmp, help_cmds[i].cmd,
			                      help_cmds[i].needle);

		/* app-icon / folder-icon -h and bare calls work without make.
		 */
		CHECK(run_cli_captured(tmp, 0, 2, app_bare, &out, &err) == 1);
		CHECK(!*out && strstr(err, "usage: mak4 app-icon <command>"));
		free(out);
		free(err);

		CHECK(run_cli_captured(tmp, 0, 2, folder_bare, &out, &err) ==
		      1);
		CHECK(!*out &&
		      strstr(err, "usage: mak4 folder-icon <command>"));
		free(out);
		free(err);

		CHECK(run_cli_captured(tmp, 0, 4, app_set_h, &out, &err) == 0);
		CHECK(!*err && strstr(out, "usage: mak4 app-icon <command>"));
		free(out);
		free(err);
	}
	pid = fork_checked();
	if (!pid) {
		const char *targets[] = { "build/missing" };
		unsetenv("MAK4_BUILT");
		silence_stderr();
		build_targets(targets, LEN(targets));
		_exit(0);
	}
	CHECK(wait_status(pid) != 0);
	remove_tree(tmp);
	puts("PASS: CLI arguments, capture status, labels and icon state");
	return 0;
}
