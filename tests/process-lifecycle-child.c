#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/panel/ready.h"

static int
mark(const char *root, const char *state)
{
	char path[PATH_MAX];
	FILE *file;
	int written;

	if (snprintf(path, sizeof(path), "%s/status.%s", root, state) >=
	    (int)sizeof(path))
		return 0;
	file = fopen(path, "w");
	if (!file)
		return 0;
	written = fputs(state, file);
	return fclose(file) == 0 && written >= 0;
}

static int
run_status_launch_child(const char *root)
{
	char path[PATH_MAX], byte;
	struct pollfd waiting;
	int fd;

	if (snprintf(path, sizeof(path), "%s/gate", root) >= (int)sizeof(path))
		return 1;
	fd = open(path, O_RDWR);
	if ((fd < 0 && errno != ENOENT) || !mark(root, "started"))
		return 1;
	if (fd >= 0) {
		waiting = (struct pollfd){ fd, POLLIN, 0 };
		if (poll(&waiting, 1, 5000) != 1 || read(fd, &byte, 1) != 1 ||
		    byte != 'x' || close(fd))
			return 1;
	}
	if (!mark(root, "done"))
		return 1;
	snprintf(path, sizeof(path), "%s/fail", root);
	return access(path, F_OK) == 0 ? 7 : 0;
}

static int
write_all_fd(int fd, const char *buf, size_t len)
{
	while (len > 0) {
		ssize_t n = write(fd, buf, len);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return -1;
		buf += n;
		len -= (size_t)n;
	}
	return 0;
}

static int
run_restore_probe(const char *out_path, const char *fifo_path, const char *opt,
                  const char *verb)
{
	char line[256], tmp[512];
	int len, fd;

	len = snprintf(line, sizeof(line), "%s %s", opt ? opt : "",
	               verb ? verb : "");
	if (len < 0 || (size_t)len >= sizeof(line))
		return 1;
	if (out_path && *out_path) {
		if (snprintf(tmp, sizeof(tmp), "%s.tmp.%d", out_path,
		             (int)getpid()) >= (int)sizeof(tmp))
			return 1;
		fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
		if (fd < 0)
			return 1;
		if (write_all_fd(fd, line, (size_t)len) < 0 || close(fd) < 0 ||
		    rename(tmp, out_path) < 0)
			return 1;
	}
	if (fifo_path && *fifo_path) {
		char fbuf[260];
		int flen = snprintf(fbuf, sizeof(fbuf), "%s\n", line);

		fd = open(fifo_path, O_WRONLY);
		if (fd >= 0 && flen > 0)
			(void)write_all_fd(fd, fbuf, (size_t)flen);
		if (fd >= 0)
			close(fd);
	}
	return 0;
}

static int
wait_barrier_fifo(const char *fifo_path)
{
	int fd = open(fifo_path, O_RDONLY);
	char b;
	ssize_t n;

	if (fd < 0)
		return -1;
	do {
		n = read(fd, &b, 1);
	} while (n < 0 && errno == EINTR);
	close(fd);
	return n == 1 ? 0 : -1;
}

int
main(int argc, char *argv[])
{
	const char *restore_out = getenv("MKD_RESTORE_OUT");
	const char *restore_fifo = getenv("MKD_RESTORE_FIFO");
	int i, fd;

	if (argc == 5 && !strcmp(argv[2], "on") && !strcmp(argv[3], "--pid"))
		return run_status_launch_child(argv[1]);
	if (argc >= 2 && !strcmp(argv[1], "guard-host")) {
		char pbuf[32];
		int n, pfd;

		if (argc < 3)
			return 2;
		n = snprintf(pbuf, sizeof(pbuf), "%d\n", (int)getpid());
		pfd = open(argv[2], O_WRONLY);
		if (pfd < 0 || n <= 0 ||
		    write_all_fd(pfd, pbuf, (size_t)n) < 0 || close(pfd) < 0)
			return 1;
		for (;;)
			pause();
	}
	if (argc >= 2 && !strcmp(argv[1], "--restore-probe")) {
		if (argc < 5)
			return 2;
		return run_restore_probe(argv[2], restore_fifo, argv[3],
		                         argv[4]);
	}
	if (restore_out || restore_fifo) {
		if (argc < 3)
			return 2;
		return run_restore_probe(restore_out, restore_fifo, argv[1],
		                         argv[2]);
	}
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
		/* Underflow safety: extra release before hold is a no-op. */
		mkd_panel_ready_release();
		mkd_panel_ready_hold();
		mkd_panel_ready_hold();
		mkd_panel_ready_dock(1);
		mkd_panel_ready();
		mkd_panel_ready_release();
		mkd_panel_ready_release();
		mkd_panel_ready_release();
		if (!getenv("MKD_PANEL_READY_FD") || fcntl(3, F_GETFD) < 0)
			return 1;
		mkd_panel_ready_dock(0);
		if (getenv("MKD_PANEL_READY_FD") || fcntl(3, F_GETFD) >= 0)
			return 1;
	}
	if (!strncmp(argv[1], "serving", 7)) {
		mkd_panel_serving();
		if (!strcmp(argv[1], "serving-exit"))
			return 23;
		if (!strcmp(argv[1], "serving-duplicate"))
			mkd_panel_serving();
		if (!strcmp(argv[1], "serving-silent"))
			for (;;)
				pause();
		if (!strcmp(argv[1], "serving")) {
			if (argc != 3)
				return 2;
			if (wait_barrier_fifo(argv[2]) < 0)
				return 1;
		}
	}
	if (!strcmp(argv[1], "delayed")) {
		if (argc > 4 && argv[4][0]) {
			if (wait_barrier_fifo(argv[4]) < 0)
				return 1;
		}
	}
	if (!strcmp(argv[1], "wrong-stubborn") || !strcmp(argv[1], "stubborn"))
		signal(SIGTERM, SIG_IGN);
	if (!strcmp(argv[1], "wrong") || !strcmp(argv[1], "wrong-stubborn")) {
		if (write(3, "X", 1) != 1)
			return 1;
	} else if (strcmp(argv[1], "silent")) {
		mkd_panel_ready();
	}
	for (;;)
		pause();
}
