#include <fcntl.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../src/util.h"

extern char **environ;
char *argv0 = "process-lookup-probe";

static double
seconds(void)
{
	struct timespec now;

	if (clock_gettime(CLOCK_MONOTONIC, &now))
		die("clock_gettime:");
	return now.tv_sec + now.tv_nsec / 1e9;
}

int
main(int argc, char **argv)
{
	posix_spawn_file_actions_t actions;
	char *command[] = {"luajit", "src/runtime", ".", "/tmp/mak4",
	    "pid", NULL, NULL};
	double start, native, scripted;
	pid_t child;
	int i, status, pid = 0;

	if (argc != 2)
		die("usage: process-lookup-probe NAME");
	command[5] = argv[1];
	if (posix_spawn_file_actions_init(&actions) ||
	    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO,
	    "/dev/null", O_WRONLY, 0))
		die("spawn actions");
	start = seconds();
	for (i = 0; i < 100; i++)
		if (!(pid = mak4_user_process_named(argv[1])))
			die("process not found");
	native = seconds() - start;
	start = seconds();
	for (i = 0; i < 100; i++) {
		if (posix_spawnp(&child, command[0], &actions, NULL,
		    command, environ) || waitpid(child, &status, 0) != child ||
		    !WIFEXITED(status) || WEXITSTATUS(status))
			die("scripted lookup failed");
	}
	scripted = seconds() - start;
	posix_spawn_file_actions_destroy(&actions);
	printf("100 lookups, %s PID %d: C %.3f ms, LuaJIT %.3f ms\n",
	    argv[1], pid, native * 1000, scripted * 1000);
	return 0;
}
