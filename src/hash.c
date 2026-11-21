/*
 * mak4-hash: SHA-256 file and stream fingerprints.
 *
 *   mak4-hash [-a 256] [FILE...]
 *
 * Prints "HEX  NAME" per file, or "HEX  -" for standard input. A name holding
 * a backslash or newline has them escaped and the line starts with one.
 */
#include <CommonCrypto/CommonDigest.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "digest.h"

static void
print(const char *md, const char *name)
{
	const char *p;

	if (strpbrk(name, "\\\n"))
		putchar('\\');
	fputs(md, stdout);
	fputs("  ", stdout);
	for (p = name; *p; p++) {
		if (*p == '\\')
			fputs("\\\\", stdout);
		else if (*p == '\n')
			fputs("\\n", stdout);
		else
			putchar(*p);
	}
	putchar('\n');
}

static int
hash(const char *name)
{
	char md[2 * CC_SHA256_DIGEST_LENGTH + 1];
	int fd, r;

	if (!strcmp(name, "-"))
		fd = 0;
	else if ((fd = open(name, O_RDONLY)) < 0) {
		fprintf(stderr, "mak4-hash: %s: %s\n", name, strerror(errno));
		return 1;
	}
	r = mak4_digest(fd, MAK4_SHA256, md);
	if (r < 0)
		fprintf(stderr, "mak4-hash: %s: %s\n", name, strerror(errno));
	if (fd != 0)
		close(fd);
	if (r < 0)
		return 1;
	print(md, name);
	return 0;
}

static int
usage(void)
{
	fputs("usage: mak4-hash [-a 256] [FILE...]\n", stderr);
	return 2;
}

int
main(int argc, char *argv[])
{
	int i = 1, status = 0;

	if (argc > 1 && !strcmp(argv[1], "-a")) {
		if (argc < 3 || strcmp(argv[2], "256"))
			return usage();
		i = 3;
	}
	if (i < argc && argv[i][0] == '-' && argv[i][1])
		return usage();
	if (i == argc)
		status = hash("-");
	for (; i < argc; i++)
		status |= hash(argv[i]);
	if (fflush(stdout) || ferror(stdout)) {
		fprintf(stderr, "mak4-hash: write error: %s\n",
		    strerror(errno));
		return 1;
	}
	return status;
}
