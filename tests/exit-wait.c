#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../src/panel/exit-wait.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	pid_t pid;

	alarm(5);
	CHECK((pid = fork()) >= 0);
	if (pid == 0) {
		pause();
		_exit(0);
	}
	CHECK(mak4_exit_wait(pid, 20) == 0);
	CHECK(kill(pid, SIGTERM) == 0);
	CHECK(mak4_exit_wait(pid, -1) == 1);
	/* Exited but not reaped. */
	CHECK(mak4_exit_wait(pid, 1000) == 1);
	CHECK(waitpid(pid, NULL, 0) == pid);
	CHECK(mak4_exit_wait(pid, 1000) == 1);
	puts("PASS: exit wait times out, sees exit, zombie and reaped pid");
	return 0;
}
