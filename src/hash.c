/*
 * mak4-hash: SHA-1 or SHA-256 digests in shasum's output format, without Perl.
 *
 *   mak4-hash [-a 1|256] [FILE...]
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

static int algorithm = 1;

static int
digest(int fd, unsigned char *md)
{
	unsigned char buf[65536];
	CC_SHA1_CTX c1;
	CC_SHA256_CTX c256;
	ssize_t n;

	if (algorithm == 1)
		CC_SHA1_Init(&c1);
	else
		CC_SHA256_Init(&c256);
	for (;;) {
		if ((n = read(fd, buf, sizeof buf)) < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			break;
		if (algorithm == 1)
			CC_SHA1_Update(&c1, buf, (CC_LONG)n);
		else
			CC_SHA256_Update(&c256, buf, (CC_LONG)n);
	}
	if (algorithm == 1)
		CC_SHA1_Final(md, &c1);
	else
		CC_SHA256_Final(md, &c256);
	return 0;
}

static void
print(const unsigned char *md, const char *name)
{
	size_t i, len;
	const char *p;

	len = algorithm == 1 ? CC_SHA1_DIGEST_LENGTH : CC_SHA256_DIGEST_LENGTH;
	if (strpbrk(name, "\\\n"))
		putchar('\\');
	for (i = 0; i < len; i++)
		printf("%02x", md[i]);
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
	unsigned char md[CC_SHA256_DIGEST_LENGTH];
	int fd, r;

	if (!strcmp(name, "-"))
		fd = 0;
	else if ((fd = open(name, O_RDONLY)) < 0) {
		fprintf(stderr, "mak4-hash: %s: %s\n", name, strerror(errno));
		return 1;
	}
	r = digest(fd, md);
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
	fputs("usage: mak4-hash [-a 1|256] [FILE...]\n", stderr);
	return 2;
}

int
main(int argc, char *argv[])
{
	int i = 1, status = 0;

	if (argc > 1 && !strcmp(argv[1], "-a")) {
		if (argc < 3)
			return usage();
		if (!strcmp(argv[2], "256"))
			algorithm = 256;
		else if (strcmp(argv[2], "1"))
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
