#define _DARWIN_C_SOURCE
#include "helpers.h"
#include "../src/cache-publish.h"

static void
contains(const char *root, const char *name, const char *data)
{
	char file[PATH_MAX], text[256];
	size_t n = strlen(data);

	snprintf(file, sizeof(file), "%s/%s", root, name);
	test_read_buf(file, text, sizeof(text));
	CHECK(strlen(text) == n && !memcmp(text, data, n));
}

int
main(void)
{
	char root[PATH_MAX], cached[PATH_MAX], temporary[PATH_MAX], file[PATH_MAX], child[PATH_MAX];
	pid_t children[8];
	int i, j, ready[2], fd;
	char token;

	test_mkdtemp(root, sizeof(root), "mak4-cache");
	snprintf(cached, sizeof(cached), "%s/cached", root);
	snprintf(temporary, sizeof(temporary), "%s/temporary", root);
	test_write_textf(temporary, "pieces.tsv", "complete");
	CHECK(cache_publish(temporary, cached) == 0);
	contains(cached, "pieces.tsv", "complete");

	test_write_textf(temporary, "pieces.tsv", "repaired");
	test_write_textf(temporary, "piece.png", "pixels");
	snprintf(file, sizeof(file), "%s/pieces.tsv", cached);
	CHECK(unlink(file) == 0);
	test_write_textf(cached, "orphan.png", "partial");
	CHECK(rename(temporary, cached) < 0 && (errno == ENOTEMPTY || errno == EEXIST));
	CHECK(cache_publish(temporary, cached) == 1);
	contains(cached, "pieces.tsv", "repaired");
	contains(cached, "piece.png", "pixels");
	contains(temporary, "orphan.png", "partial");
	test_rmtree(temporary);

	snprintf(file, sizeof(file), "%s/piece.png", cached);
	CHECK((fd = open(file, O_RDONLY)) >= 0 && pipe(ready) == 0);
	for (i = 0; i < 8; i++) {
		CHECK((children[i] = fork()) >= 0);
		if (!children[i]) {
			close(ready[1]);
			CHECK(read(ready[0], &token, 1) == 1);
			for (j = 0; j < 20; j++) {
				snprintf(child, sizeof(child), "%s/child-%d-%d", root, i, j);
				test_write_textf(child, "pieces.tsv", "repaired");
				test_write_textf(child, "piece.png", "pixels");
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
	for (i = 0; i < 8; i++)
		CHECK(test_wait_pid(children[i]) == 0);
	CHECK(read(fd, file, sizeof(file)) == 6 && !memcmp(file, "pixels", 6) && close(fd) == 0);
	test_rmtree(root);
	puts("PASS: incomplete cache repair and concurrent atomic publication");
	return 0;
}
