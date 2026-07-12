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
	if (!strcmp(argv[1], "delayed"))
		usleep(120000);
	if (!strcmp(argv[1], "wrong")) {
		if (write(3, "X", 1) != 1)
			return 1;
	} else if (strcmp(argv[1], "silent")) {
		mak4_panel_ready();
	}
	for (;;)
		pause();
}
