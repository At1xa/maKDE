#include "helpers.h"
#define main mak4_main
#include "../src/mak4.c"
#undef main

static const char *scenario, *trace_path;

static pid_t
fixture_spawn(char *const argv[], int out_fd, int err_fd, const char *chdir_to)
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
	trace = fopen(trace_path, "a");
	CHECK(trace);
	if (strstr(file, "/build/mak4-root")) {
		CHECK(!strcmp(argv[1], "run") && argv[2] && !argv[3]);
		call = "broker";
	} else if (!strcmp(file, "/usr/bin/sudo")) {
		CHECK(!strcmp(argv[1], "-n") && !strcmp(argv[3], "serve"));
		call = "sudo";
	} else {
		char *expected = pathf("%s/build/mak4-root", root);
		CHECK(!strcmp(file, "/usr/bin/osascript") &&
		      !strcmp(argv[1], "-e") &&
		      strstr(argv[2], "with administrator privileges") &&
		      !strcmp(argv[3], expected) && !strcmp(argv[4], "serve"));
		free(expected);
		call = "prompt";
	}
	fprintf(trace, "%s\n", call);
	CHECK(fclose(trace) == 0);
	_exit(strcmp(scenario, call) != 0);
}

static void
attempt(const char *mode, const char *expected, int status)
{
	char *text;

	scenario = mode;
	CHECK(mak4_write_text(trace_path, "") == 0 &&
	      elevate_once() == status);
	text = read_text(trace_path);
	CHECK(text && !strcmp(text, expected));
	free(text);
}

int
main(void)
{
	char tmp[PATH_MAX];

	CHECK(geteuid() != 0);
	test_mkdtemp(tmp, sizeof(tmp), "mak4-elevation");
	root = tmp;
	trace_path = pathf("%s/trace", tmp);
	spawn_proc = fixture_spawn;
	CHECK(setenv("MAK4_ROOT", tmp, 1) == 0);
	unsetenv("MAK4_ROOT_SOCKET");
	unsetenv("MAK4_ADMIN_REFUSED");
	attempt("broker", "broker\n", 0);
	attempt("sudo", "broker\nsudo\n", 0);
	attempt("prompt", "broker\nsudo\nprompt\n", 0);
	attempt("cancel", "broker\nsudo\nprompt\n", 1);
	CHECK(getenv("MAK4_ADMIN_REFUSED"));
	attempt("prompt", "", 1);
	unsetenv("MAK4_ADMIN_REFUSED");
	CHECK(setenv("MAK4_NO_PROMPT", "1", 1) == 0);
	attempt("broker", "broker\n", 0);
	attempt("prompt", "broker\nsudo\n", 1);
	CHECK(getenv("MAK4_ADMIN_REFUSED"));
	unsetenv("MAK4_ADMIN_REFUSED");
	unsetenv("MAK4_NO_PROMPT");
	attempt("broker", "broker\n", 0);
	mak4_remove_tree(tmp, 0);
	free((void *)trace_path);
	puts("PASS: broker reuse, noninteractive sudo first, administrator "
	     "prompt, success/cancellation and per-run refusal");
	return 0;
}
