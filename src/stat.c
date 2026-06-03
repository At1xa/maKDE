/*
 * mak4-stat: runs COMMAND and appends its peak RSS in bytes to $MAK4_PEAK.
 * The peak is the largest RSS of COMMAND or any descendant it waited for.
 *
 *   mak4-stat peak COMMAND [ARG...]
 */
#include <sys/resource.h>
#include <sys/wait.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int
main(int argc, char *argv[])
{
	struct rusage ru;
	const char *file;
	FILE *fp;
	pid_t pid;
	int status;

	if (argc < 3 || strcmp(argv[1], "peak")) {
		fputs("usage: mak4-stat peak COMMAND [ARG...]\n", stderr);
		return 2;
	}
	if ((pid = fork()) == 0) {
		execvp(argv[2], argv + 2);
		fprintf(stderr, "mak4-stat: %s: %s\n", argv[2], strerror(errno));
		_exit(127);
	}
	if (pid < 0 || wait4(pid, &status, 0, &ru) != pid)
		return 1;
	if ((file = getenv("MAK4_PEAK")) && (fp = fopen(file, "a"))) {
		fprintf(fp, "%ld\n", (long)ru.ru_maxrss);
		fclose(fp);
	}
	return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
