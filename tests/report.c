#define main report_main
#include "../src/report.c"
#undef main

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

int
main(void)
{
	uint64_t bytes;
	pid_t child;
	int i, status;
	char text[32];

	CHECK(rss(getpid()) > 0);
	CHECK(rss(1) > 0);
	CHECK(setenv("PATH", "/nonexistent", 1) == 0);
	for (i = 0; i < 8; i++) {
		bytes = psrss(getpid());
		CHECK(bytes > 0 && bytes % 1024 == 0);
	}
	CHECK(psrss(2147483647) == 0);
	CHECK(waitpid(-1, &status, WNOHANG) < 0 && errno == ECHILD);
	megabytes(0, text, sizeof(text));
	CHECK(!strcmp(text, "-"));
	child = fork();
	CHECK(child >= 0);
	if (!child) {
		close(STDOUT_FILENO);
		_exit(psrss(getpid()) ? 0 : 1);
	}
	CHECK(waitpid(child, &status, 0) == child);
	CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
	puts("PASS: native RSS, direct ps capture, KiB conversion, "
	    "unavailable values and child cleanup");
	return 0;
}
