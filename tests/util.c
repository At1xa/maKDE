#define _DARWIN_C_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/util.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

char *argv0 = "util-test";

static unsigned
mode(const char *path)
{
	struct stat st;

	CHECK(stat(path, &st) == 0);
	return st.st_mode & 07777;
}

int
main(void)
{
	char directory[] = "/private/tmp/mak4-util.XXXXXX";
	char *source, *target, *link, *missing, *result;
	char *nested, *external;
	unsigned char payload[131073];
	unsigned previous;
	int fd;
	int channel[2], partial;
	size_t i;

	CHECK(mkdtemp(directory));
	for (partial = 0; partial < 2; partial++) {
		CHECK(pipe(channel) == 0);
		CHECK(fcntl(channel[0], F_SETFL, O_NONBLOCK) == 0);
		CHECK(write(channel[1], "partial", 7) == 7);
		result = read_descriptor(channel[0], partial);
		CHECK(partial ? result && !strcmp(result, "partial") : !result);
		free(result);
		CHECK(close(channel[0]) == 0 && close(channel[1]) == 0);
	}
	source = pathf("%s/source", directory);
	target = pathf("%s/target", directory);
	link = pathf("%s/link", directory);
	missing = pathf("%s/missing", directory);
	for (i = 0; i < sizeof(payload); i++)
		payload[i] = (unsigned char)i;
	fd = open(source, O_CREAT | O_WRONLY, 0751);
	CHECK(fd >= 0);
	CHECK(write(fd, payload, sizeof(payload)) == sizeof(payload));
	CHECK(close(fd) == 0 && chmod(source, 0751) == 0);
	previous = umask(0);
	CHECK(mak4_copy_file(source, target, 0) == 0);
	umask(previous);
	CHECK(mode(target) == 0751);
	result = read_text(target);
	CHECK(result && !memcmp(result, payload, sizeof(payload)));
	CHECK(result[sizeof(payload)] == '\0');
	free(result);
	CHECK(chmod(target, 0600) == 0);
	CHECK(mak4_copy_file(source, target, 0) == 0);
	CHECK(mode(target) == 0600);
	CHECK(symlink(target, link) == 0);
	CHECK(mak4_copy_file(source, link, 0644) == 0);
	CHECK(mode(target) == 0644);
	CHECK(mak4_copy_file(missing, target, 0644) < 0 && errno == ENOENT);
	result = read_text(target);
	CHECK(result && !memcmp(result, payload, sizeof(payload)));
	free(result);
	nested = pathf("%s/tree/sub", directory);
	external = pathf("%s/link", nested);
	mkdir_p(nested);
	mkdir_p(nested);
	CHECK(symlink(source, external) == 0);
	mak4_remove_tree(nested, 1);
	CHECK(access(nested, F_OK) < 0 && errno == ENOENT);
	CHECK(access(source, F_OK) == 0);
	mak4_remove_tree(nested, 1);
	mak4_remove_tree(nested, 0);
	free(external);
	free(nested);
	nested = pathf("%s/tree", directory);
	mak4_remove_tree(nested, 1);
	free(nested);
	CHECK(unlink(link) == 0 && unlink(target) == 0 && unlink(source) == 0);
	CHECK(rmdir(directory) == 0);
	free(source);
	free(target);
	free(link);
	free(missing);
	puts("PASS: shared copy preserves binary data, modes and symlinks");
	return 0;
}
