/*
 * mak4-stat: memory figures for mak4's run summary.
 *
 *   mak4-stat peak COMMAND [ARG...]   run COMMAND, append its peak bytes to $MAK4_PEAK
 *   mak4-stat mem PID...              print each process's footprint in bytes, 0 if unknown
 *
 * The peak is the largest resident size of COMMAND or any descendant it waited for.
 */
#include <sys/resource.h>
#include <sys/wait.h>

#include <errno.h>
#include <libproc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int
peak(char **argv)
{
	struct rusage ru;
	const char *file;
	FILE *fp;
	pid_t pid;
	int status;

	if ((pid = fork()) == 0) {
		execvp(argv[0], argv);
		fprintf(stderr, "mak4-stat: %s: %s\n", argv[0], strerror(errno));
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

static int
mem(int argc, char **argv)
{
	struct rusage_info_v4 ri;
	int i;

	for (i = 0; i < argc; i++) {
		if (proc_pid_rusage(atoi(argv[i]), RUSAGE_INFO_V4,
		                    (rusage_info_t *)&ri) < 0)
			ri.ri_phys_footprint = 0;
		printf("%llu\n", (unsigned long long)ri.ri_phys_footprint);
	}
	return 0;
}

int
main(int argc, char *argv[])
{
	if (argc >= 3 && !strcmp(argv[1], "peak"))
		return peak(argv + 2);
	if (argc >= 2 && !strcmp(argv[1], "mem"))
		return mem(argc - 2, argv + 2);
	fputs("usage: mak4-stat peak COMMAND [ARG...]\n"
	      "       mak4-stat mem PID...\n", stderr);
	return 2;
}
