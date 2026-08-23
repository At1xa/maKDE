#define _DARWIN_C_SOURCE

#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/cache-publish.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s (errno %d)\n", \
                    __FILE__, __LINE__, #e, errno); \
                exit(1); \
        } \
} while (0)

static void
path(char *out, size_t size, const char *root, const char *name)
{
	CHECK(snprintf(out, size, "%s/%s", root, name) < (int)size);
}

static void
put(const char *root, const char *name, const char *data)
{
	char file[1024];
	int fd;
	size_t length = strlen(data);

	path(file, sizeof(file), root, name);
	CHECK((fd = open(file, O_WRONLY | O_CREAT | O_TRUNC, 0600)) >= 0);
	CHECK(write(fd, data, length) == (ssize_t)length);
	CHECK(close(fd) == 0);
}

static void
contains(const char *root, const char *name, const char *data)
{
	char file[1024], text[256];
	int fd;
	ssize_t length;

	path(file, sizeof(file), root, name);
	CHECK((fd = open(file, O_RDONLY)) >= 0);
	length = read(fd, text, sizeof(text));
	CHECK(length == (ssize_t)strlen(data));
	CHECK(!memcmp(text, data, length));
	CHECK(close(fd) == 0);
}

static void
clear(const char *root, const char *name)
{
	char file[1024];

	path(file, sizeof(file), root, name);
	CHECK(unlink(file) == 0 || errno == ENOENT);
}

int
main(void)
{
	char root[] = "/private/tmp/mak4-cache.XXXXXX";
	char cached[1024], temporary[1024], file[1024], child[1024];
	pid_t children[8];
	int i, j, n, ready[2], status, fd;
	char token;

	CHECK(mkdtemp(root));
	path(cached, sizeof(cached), root, "cached");
	path(temporary, sizeof(temporary), root, "temporary");
	CHECK(mkdir(temporary, 0700) == 0);
	put(temporary, "pieces.tsv", "complete");
	CHECK(cache_publish(temporary, cached) == 0);
	contains(cached, "pieces.tsv", "complete");

	CHECK(mkdir(temporary, 0700) == 0);
	put(temporary, "pieces.tsv", "repaired");
	put(temporary, "piece.png", "pixels");
	clear(cached, "pieces.tsv");
	put(cached, "orphan.png", "partial");
	CHECK(rename(temporary, cached) < 0);
	CHECK(errno == ENOTEMPTY || errno == EEXIST);
	CHECK(cache_publish(temporary, cached) == 1);
	contains(cached, "pieces.tsv", "repaired");
	contains(cached, "piece.png", "pixels");
	contains(temporary, "orphan.png", "partial");
	clear(temporary, "orphan.png");
	CHECK(rmdir(temporary) == 0);

	path(file, sizeof(file), cached, "piece.png");
	CHECK((fd = open(file, O_RDONLY)) >= 0);
	CHECK(pipe(ready) == 0);
	for (i = 0; i < 8; i++) {
		CHECK((children[i] = fork()) >= 0);
		if (!children[i]) {
			close(ready[1]);
			CHECK(read(ready[0], &token, 1) == 1);
			for (j = 0; j < 20; j++) {
				n = snprintf(child, sizeof(child),
				    "%s/child-%d-%d", root, i, j);
				CHECK(n >= 0 && n < (int)sizeof(child));
				CHECK(mkdir(child, 0700) == 0);
				put(child, "pieces.tsv", "repaired");
				put(child, "piece.png", "pixels");
				CHECK(cache_publish(child, cached) == 1);
			}
			_exit(0);
		}
	}
	close(ready[0]);
	CHECK(write(ready[1], "xxxxxxxx", 8) == 8);
	close(ready[1]);
	for (i = 0; i < 1000; i++) {
		contains(cached, "pieces.tsv", "repaired");
		contains(cached, "piece.png", "pixels");
	}
	for (i = 0; i < 8; i++) {
		CHECK(waitpid(children[i], &status, 0) == children[i]);
		CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
	}
	CHECK(read(fd, file, sizeof(file)) == 6);
	CHECK(!memcmp(file, "pixels", 6));
	CHECK(close(fd) == 0);
	for (i = 0; i < 8; i++)
		for (j = 0; j < 20; j++) {
			n = snprintf(child, sizeof(child), "%s/child-%d-%d",
			    root, i, j);
			CHECK(n >= 0 && n < (int)sizeof(child));
			clear(child, "pieces.tsv");
			clear(child, "piece.png");
			CHECK(rmdir(child) == 0);
		}
	clear(cached, "pieces.tsv");
	clear(cached, "piece.png");
	CHECK(rmdir(cached) == 0);
	CHECK(rmdir(root) == 0);
	puts("PASS: incomplete cache repair and concurrent "
	    "atomic publication");
	return 0;
}
