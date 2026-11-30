#include "helpers.h"
int fixture_execvp(const char *file, char *const argv[]);
#define execvp fixture_execvp
#define main mak4_main
#include "../src/mak4.c"
#undef main
#undef execvp

static const char *scenario, *trace_path;

int fixture_execvp(const char *file, char *const argv[]) {
	FILE *trace = fopen(trace_path, "a");
	const char *call;
	CHECK(trace);
	if (strstr(file, "/build/mak4-root")) {
		CHECK(!strcmp(argv[1], "run") && argv[2] && !argv[3]); call = "broker";
	} else if (!strcmp(file, "/usr/bin/sudo")) {
		CHECK(!strcmp(argv[1], "-n") && !strcmp(argv[3], "serve")); call = "sudo";
	} else {
		char *expected = pathf("%s/build/mak4-root", root);
		CHECK(!strcmp(file, "/usr/bin/osascript") && !strcmp(argv[1], "-e") &&
		    strstr(argv[2], "with administrator privileges") && !strcmp(argv[3], expected) && !strcmp(argv[4], "serve"));
		free(expected); call = "prompt";
	}
	fprintf(trace, "%s\n", call);
	CHECK(fclose(trace) == 0);
	_exit(strcmp(scenario, call) != 0);
}

static void attempt(const char *mode, const char *expected, int status) {
	char *text;
	scenario = mode;
	CHECK(write_text(trace_path, "") == 0 && elevate_once() == status);
	text = read_text(trace_path);
	CHECK(text && !strcmp(text, expected));
	free(text);
}

int main(void) {
	char tmp[PATH_MAX], *marker;
	CHECK(geteuid() != 0);
	test_mkdtemp(tmp, sizeof(tmp), "mak4-elevation");
	root = tmp; marker = pathf("%s/.installed", tmp); trace_path = pathf("%s/trace", tmp);
	CHECK(write_text(marker, "") == 0);
	unsetenv("MAK4_ADMIN_REFUSED");
	attempt("broker", "broker\n", 0);
	attempt("sudo", "broker\nsudo\n", 0);
	attempt("prompt", "broker\nsudo\nprompt\n", 0);
	attempt("cancel", "broker\nsudo\nprompt\n", 1);
	CHECK(getenv("MAK4_ADMIN_REFUSED"));
	attempt("prompt", "", 1);
	unsetenv("MAK4_ADMIN_REFUSED");
	attempt("broker", "broker\n", 0);
	remove_tree(tmp); free((void *)trace_path); free(marker);
	puts("PASS: broker reuse, noninteractive sudo first, administrator prompt, success/cancellation and per-run refusal");
	return 0;
}
