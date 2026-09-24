#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int
mark(const char *root, const char *stage, const char *state)
{
	char path[PATH_MAX];
	FILE *file;
	int written;

	if (snprintf(path, sizeof(path), "%s/%s.%s", root, stage, state) >=
	    (int)sizeof(path))
		return 0;
	file = fopen(path, "w");
	if (!file)
		return 0;
	written = fputs(state, file);
	return fclose(file) == 0 && written >= 0;
}

int
main(int argc, char **argv)
{
	char path[PATH_MAX], byte;
	const char *stage;
	struct pollfd waiting;
	int fd;

	if (argc == 5 && !strcmp(argv[2], "on"))
		stage = "status";
	else if (argc == 3 && !strcmp(argv[2], "icons"))
		stage = "icons";
	else
		return 2;
	if (snprintf(path, sizeof(path), "%s/gate", argv[1]) >=
	    (int)sizeof(path))
		return 1;
	fd = open(path, O_RDWR);
	if ((fd < 0 && errno != ENOENT) || !mark(argv[1], stage, "started"))
		return 1;
	if (fd >= 0) {
		waiting = (struct pollfd){fd, POLLIN, 0};
		if (poll(&waiting, 1, 5000) != 1 ||
		    read(fd, &byte, 1) != 1 || byte != 'x' || close(fd))
			return 1;
	}
	if (!mark(argv[1], stage, "done"))
		return 1;
	snprintf(path, sizeof(path), "%s/fail", argv[1]);
	return access(path, F_OK) == 0 ? 7 : 0;
}
