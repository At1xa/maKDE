#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/panel/ready.h"

int
main(int argc, char *argv[])
{
	int i, fd;

	if (argc < 2)
		return 2;
	printf("pid=%d session=%d stdin=%d\n", getpid(), getsid(0), getchar());
	for (i = 1; i < argc; i++)
		printf("arg=%s\n", argv[i]);
	if (argc > 3) {
		fd = atoi(argv[3]);
		printf("inherited=%d\n", fcntl(fd, F_GETFD));
	}
	fflush(stdout);
	if (!strcmp(argv[1], "exit"))
		return 23;
	if (!strcmp(argv[1], "closed")) {
		close(3);
		for (;;)
			pause();
	}
	if (!strcmp(argv[1], "holds")) {
		mak4_panel_ready_hold();
		mak4_panel_ready_hold();
		mak4_panel_ready_dock(1);
		mak4_panel_ready();
		mak4_panel_ready_release();
		mak4_panel_ready_release();
		if (!getenv("MAK4_PANEL_READY_FD") || fcntl(3, F_GETFD) < 0)
			return 1;
		mak4_panel_ready_dock(0);
		if (getenv("MAK4_PANEL_READY_FD") || fcntl(3, F_GETFD) >= 0)
			return 1;
	}
	if (!strncmp(argv[1], "serving", 7)) {
		mak4_panel_serving();
		if (!strcmp(argv[1], "serving-exit"))
			return 23;
		if (!strcmp(argv[1], "serving-duplicate"))
			mak4_panel_serving();
		if (!strcmp(argv[1], "serving-silent"))
			for (;;)
				pause();
		if (!strcmp(argv[1], "serving")) {
			if (argc != 3)
				return 2;
			for (i = 0; i < 200 && access(argv[2], F_OK); i++)
				usleep(10000);
			if (access(argv[2], F_OK))
				return 1;
		}
	}
	if (!strcmp(argv[1], "delayed"))
		usleep(120000);
	if (!strcmp(argv[1], "wrong-stubborn") || !strcmp(argv[1], "stubborn"))
		signal(SIGTERM, SIG_IGN);
	if (!strcmp(argv[1], "wrong") || !strcmp(argv[1], "wrong-stubborn")) {
		if (write(3, "X", 1) != 1)
			return 1;
	} else if (strcmp(argv[1], "silent")) {
		mak4_panel_ready();
	}
	for (;;)
		pause();
}
