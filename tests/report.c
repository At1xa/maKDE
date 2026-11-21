#include <sys/types.h>
#include <unistd.h>

static unsigned launches;

static pid_t
countedfork(void)
{
	launches++;
	return fork();
}

#define fork countedfork
#define main report_main
#include "../src/report.c"
#undef main
#undef fork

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
	struct proc_taskinfo info;
	pid_t child;
	int i, status, readable;
	char text[32];
	struct kinfo_proc *snapshot;
	size_t count, index;
	int found = 0;
	char name[2 * MAXCOMLEN + 1];

	snapshot = mak4_processes(&count);
	for (index = 0; index < count; index++)
		found |= snapshot[index].kp_proc.p_pid == getpid();
	free(snapshot);
	CHECK(found);
	CHECK(proc_name(getpid(), name, sizeof(name)) > 0);
	CHECK(mak4_process_named(name) > 0);
	CHECK(mak4_process_named(name) <= getpid());
	CHECK(mak4_user_process_named(name) > 0);
	CHECK(mak4_user_process_named(name) <= getpid());
	CHECK(!mak4_user_process_named("mak4-no-such-process"));

	CHECK(rss(getpid()) > 0);
	CHECK(launches == 0);
	readable = proc_pidinfo(1, PROC_PIDTASKINFO, 0, &info,
	    sizeof(info)) == sizeof(info);
	CHECK(rss(1) > 0);
	CHECK(launches == (readable ? 0U : 1U));
	launches = 0;
	CHECK(rss(2147483647) == 0);
	CHECK(launches == 0);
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
	launches = 0;
	CHECK(rss(child) == 0);
	CHECK(launches == 0);
	puts("PASS: RSS subprocess counts, permission-only fallback, KiB "
	    "conversion, unavailable values and child cleanup");
	return 0;
}
