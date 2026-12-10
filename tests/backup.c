/* Icon-cache backup files (src/icon-cache.c): mak4_icon_write() stores
 * NAME.gz, mak4_icon_read() returns the original bytes, accepts an
 * uncompressed legacy NAME and rejects a truncated archive. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <limits.h>
#include <objc/objc.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include "../src/icon-bitmap.h"
#include "../src/util.h"
#include "../src/icon-cache.h"
#include "helpers.h"

char *argv0 = "backup-test";

int
main(void)
{
	char tmp[PATH_MAX], orig[PATH_MAX], p[PATH_MAX], pgz[PATH_MAX];
	char err[MAK4_ICON_ERRSZ];
	unsigned char *a, *b;
	size_t alen = 1u << 20, blen = 65537;
	struct mak4_icon_bytes got = { 0 }, gotgz = { 0 };
	int rejected;

	test_mkdtemp(tmp, sizeof(tmp), "mak4-backup-test");
	snprintf(orig, sizeof(orig), "%s/original", tmp);
	test_mkdir_p(orig);
	snprintf(p, sizeof(p), "%s/a.isdata", orig);
	snprintf(pgz, sizeof(pgz), "%s.gz", p);

	a = malloc(alen);
	b = malloc(blen);
	CHECK(a && b);
	memset(a, 42, alen);
	memset(b, 99, blen);

	CHECK(mak4_icon_write(p, a, alen, err, sizeof(err)) == 0);
	check_that(!test_exists(p) && test_exists(pgz),
	           "write() stores only the compressed NAME.gz");
	CHECK(mak4_icon_read(p, &got, err, sizeof(err)) == 0);
	CHECK(mak4_icon_read(pgz, &gotgz, err, sizeof(err)) == 0);
	check_that(got.len == alen && memcmp(got.data, a, alen) == 0 &&
	                   gotgz.len == alen &&
	                   memcmp(gotgz.data, a, alen) == 0,
	           "read() by either name returns the original 1 MiB");
	mak4_icon_bytes_free(&got);
	mak4_icon_bytes_free(&gotgz);

	CHECK(mak4_icon_write(p, b, blen, err, sizeof(err)) == 0);
	CHECK(mak4_icon_read(p, &got, err, sizeof(err)) == 0);
	check_that(got.len == blen && memcmp(got.data, b, blen) == 0,
	           "a second write() replaces the first");
	mak4_icon_bytes_free(&got);

	test_write_bytes(p, "legacy", 6, 0644);
	CHECK(mak4_icon_read(p, &got, err, sizeof(err)) == 0);
	check_that(got.len == 6 && memcmp(got.data, "legacy", 6) == 0,
	           "an uncompressed legacy NAME takes precedence");
	mak4_icon_bytes_free(&got);

	CHECK(unlink(p) == 0);
	CHECK(truncate(pgz, 20) == 0);
	rejected = mak4_icon_read(p, &got, err, sizeof(err)) < 0;
	mak4_icon_bytes_free(&got);
	check_that(rejected, "a truncated archive is rejected");

	free(a);
	free(b);
	test_rmtree(tmp);
	return check_finish("Icon-cache backup");
}
