/*
 * mak4-stat: measurements for the mak4 command.
 *
 *   mak4-stat ms
 *   mak4-stat peak COMMAND [ARG...]
 *
 * ms prints a monotonic clock in milliseconds; only differences mean much.
 * peak runs COMMAND and appends its peak RSS in bytes to $MAK4_PEAK.
 * The peak is the largest RSS of COMMAND or any descendant it waited for.
 */
#include <sys/resource.h>
#include <sys/wait.h>

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int
ms(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_MONOTONIC, &ts)) {
		fprintf(stderr, "mak4-stat: clock_gettime: %s\n",
		    strerror(errno));
		return 1;
	}
	printf("%llu\n", (unsigned long long)((uint64_t)ts.tv_sec * 1000 +
	    (uint64_t)ts.tv_nsec / 1000000));
	return 0;
}

static int
peak(char *argv[])
{
	struct rusage ru;
	const char *file;
	FILE *fp;
	pid_t pid;
	int status;

	if ((pid = fork()) == 0) {
		execvp(argv[0], argv);
		fprintf(stderr, "mak4-stat: %s: %s\n", argv[0],
		    strerror(errno));
		_exit(127);
	}
	if (pid < 0 || wait4(pid, &status, 0, &ru) != pid)
		return 1;
	if ((file = getenv("MAK4_PEAK")) && (fp = fopen(file, "a"))) {
		fprintf(fp, "%ld\n", (long)ru.ru_maxrss);
		fclose(fp);
	}
	if (WIFEXITED(status))
		return WEXITSTATUS(status);
	return 128 + WTERMSIG(status);
}

int
main(int argc, char *argv[])
{
	if (argc == 2 && !strcmp(argv[1], "ms"))
		return ms();
	if (argc >= 3 && !strcmp(argv[1], "peak"))
		return peak(argv + 2);
	fputs("usage: mak4-stat ms\n"
	    "       mak4-stat peak COMMAND [ARG...]\n", stderr);
	return 2;
}
