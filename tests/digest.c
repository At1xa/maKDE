#define _DARWIN_C_SOURCE
#include <CommonCrypto/CommonDigest.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/digest.h"

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

int
main(void)
{
	char path[] = "/private/tmp/mak4-digest.XXXXXX", hex[65], block[1000];
	const char *md5empty = "d41d8cd98f00b204e9800998ecf8427e";
	FILE *file;
	int fd, i;

	fd = mkstemp(path);
	CHECK(fd >= 0);
	CHECK(!mak4_file_digest(path, MAK4_MD5, hex));
	CHECK(!strcmp(hex, md5empty));
	CHECK(write(fd, "abc", 3) == 3);
	CHECK(!mak4_file_digest(path, MAK4_MD5, hex));
	CHECK(!strcmp(hex, "900150983cd24fb0d6963f7d28e17f72"));
	CHECK(!mak4_file_digest(path, MAK4_SHA256, hex));
	CHECK(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223"
	    "b00361a396177a9cb410ff61f20015ad"));
	CHECK(!mak4_digest(fd, MAK4_MD5, hex));
	CHECK(!strcmp(hex, md5empty));
	CHECK(lseek(fd, 0, SEEK_CUR) == 3);
	CHECK(fcntl(fd, F_GETFD) >= 0);
	CHECK(!ftruncate(fd, 0) && lseek(fd, 0, SEEK_SET) == 0);
	file = fdopen(dup(fd), "w");
	CHECK(file);
	memset(block, 'a', sizeof(block));
	for (i = 0; i < 1000; i++)
		CHECK(fwrite(block, 1, sizeof(block), file) == sizeof(block));
	CHECK(!fclose(file));
	CHECK(!mak4_file_digest(path, MAK4_MD5, hex));
	CHECK(!strcmp(hex, "7707d6ae4e027c70eea2a935c2296f21"));
	CHECK(!mak4_file_digest(path, MAK4_SHA256, hex));
	CHECK(!strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67"
	    "f1809a48a497200e046d39ccc7112cd0"));
	strcpy(hex, "unchanged");
	CHECK(mak4_file_digest(".", MAK4_MD5, hex) < 0 && errno == EISDIR);
	CHECK(!strcmp(hex, "unchanged"));
	CHECK(!close(fd) && !unlink(path));
	CHECK(mak4_file_digest(path, MAK4_SHA256, hex) < 0 && errno == ENOENT);
	CHECK(!strcmp(hex, "unchanged"));
	memset(hex, 0xa5, sizeof(hex));
	CHECK(mak4_digest(-1, MAK4_SHA256, hex) < 0 && errno == EBADF);
	for (i = 0; i < (int)sizeof(hex); i++)
		CHECK((unsigned char)hex[i] == 0xa5);
	puts("PASS: MD5/SHA-256 known vectors, streaming blocks, descriptor "
	    "ownership, offsets and unchanged output on read failures");
	return 0;
}
