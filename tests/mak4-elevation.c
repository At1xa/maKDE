#define execvp fixture_execvp
#define main mak4_main
#include "../src/mak4.c"
#undef main
#undef execvp

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static const char *scenario, *trace_path;

int
fixture_execvp(const char *file, char *const argv[])
{
	FILE *trace = fopen(trace_path, "a");
	const char *call;
	int status;
	char *expected;

	CHECK(trace);
	if (strstr(file, "/build/mak4-root")) {
		CHECK(!strcmp(argv[1], "run") && argv[2] && !argv[3]);
		call = "broker";
	} else if (!strcmp(file, "/usr/bin/sudo")) {
		CHECK(!strcmp(argv[1], "-n"));
		CHECK(!strcmp(argv[3], "serve"));
		call = "sudo";
	} else {
		CHECK(!strcmp(file, "/usr/bin/env"));
		expected = pathf("SUDO_ASKPASS=%s/build/mak4-askpass", root);
		CHECK(!strcmp(argv[1], expected));
		free(expected);
		CHECK(!strcmp(argv[2], "/usr/bin/sudo"));
		CHECK(!strcmp(argv[3], "-A"));
		CHECK(!strcmp(argv[5], "serve"));
		call = "askpass";
	}
	fprintf(trace, "%s\n", call);
	CHECK(fclose(trace) == 0);
	status = strcmp(scenario, call) != 0;
	_exit(status);
}

static void
attempt(const char *mode, const char *expected, int status)
{
	char *text;

	scenario = mode;
	CHECK(write_text(trace_path, "") == 0);
	CHECK(elevate_once() == status);
	text = read_text(trace_path);
	CHECK(text && !strcmp(text, expected));
	free(text);
}

int
main(void)
{
	char tmp[] = "/private/tmp/mak4-elevation.XXXXXX";
	char *marker;

	CHECK(geteuid() != 0);
	CHECK(mkdtemp(tmp));
	root = tmp;
	marker = pathf("%s/.installed", tmp);
	CHECK(write_text(marker, "") == 0);
	trace_path = pathf("%s/trace", tmp);
	unsetenv("MAK4_ADMIN_REFUSED");
	attempt("broker", "broker\n", 0);
	attempt("sudo", "broker\nsudo\n", 0);
	attempt("askpass", "broker\nsudo\naskpass\n", 0);
	attempt("cancel", "broker\nsudo\naskpass\n", 1);
	CHECK(getenv("MAK4_ADMIN_REFUSED"));
	attempt("askpass", "", 1);
	unsetenv("MAK4_ADMIN_REFUSED");
	attempt("broker", "broker\n", 0);
	remove_tree(tmp);
	free((void *)trace_path);
	free(marker);
	puts("PASS: broker reuse, noninteractive sudo first, native askpass, "
	    "success/cancellation and per-run refusal");
	return 0;
}
