/* Pack runtime files into a deterministic zlib-compressed bundle. */
#define _DARWIN_C_SOURCE
#include <CommonCrypto/CommonDigest.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include "bundle.h"
#include "digest.h"
#include "util.h"
#define PM PATH_MAX
#define HV(c) ((c) >= 'a' ? (c) - 'a' + 10 : (c) - '0')
#define S(a, b) (!strcmp((a), (b)))
#define P mak4_starts
#define W(c, x) ((c) ? (void)(x) : (void)0)
#define D(c, ...) W(c, die(__VA_ARGS__))
#define I(c, ...)            \
        if (c) {             \
                __VA_ARGS__; \
        }
#define SB(p, n) mak4_sb_add(&raw, (p), (n))
char *argv0 = "mak4-pack";
static void
putbe(unsigned char *p, int n, uint64_t v)
{
	while (n--)
		p[n] = (unsigned char)v, v >>= 8;
}
static void
collect(struct vec *out, const char *p)
{
	char r[PM], ch[PM];
	const char *s = p, *sl, *b;
	struct stat st;
	struct vec k;
	size_t l, i;
	while (s && s[0] == '.' && s[1] == '/')
		s += 2;
	for (l = s ? strlen(s) : 0; l > 0 && s[l - 1] == '/'; l--)
		;
	D(!s || l >= PM || !mk4b_relpath_ok(s, l), "invalid bundle path: %s",
	  p);
	memcpy(r, s, l), r[l] = 0, sl = strrchr(r, '/'), b = sl ? sl + 1 : r;
	I(S(b, ".DS_Store") || S(r, "assets/sources") ||
	          P(r, "assets/sources/") || S(r, "assets/tasks/frames") ||
	          P(r, "assets/tasks/frames/") ||
	          (P(r, "assets/build-") && !strchr(r + 13, '/') && l >= 16 &&
	           S(r + l - 3, ".sh")),
	  return);
	D(lstat(r, &st) < 0, "lstat %s:", r);
	I(!S_ISDIR(st.st_mode), W(S_ISREG(st.st_mode), vpush(out, r)); return);
	D(mak4_list_entries(r, &k, 0) < 0, "opendir %s:", r);
	for (i = 0; i < k.n; i++)
		D(snprintf(ch, PM, "%s/%s", r, k.v[i]) >= PM,
		  "path too long: %s/%s", r, k.v[i]),
			collect(out, ch);
	vfree(&k);
}
int
main(int ac, char **av)
{
	struct vec v = { 0 };
	struct mak4_sb raw = { 0 };
	struct stat st;
	unsigned char eh[MK4B_ENT], *out, *buf;
	char h[65];
	const char *p;
	uLong cl;
	size_t i, kp = 0, pl, sz;
	FILE *f;
	I(ac < 3, return fputs("usage: mak4-pack OUTPUT PATH...\n", stderr),
	  2);
	for (i = 2; (int)i < ac; i++)
		collect(&v, av[i]);
	qsort(v.v, v.n, sizeof(*v.v), mak4_name_cmp);
	for (i = 0; i < v.n; i++)
		W(!kp || !S(v.v[kp - 1], v.v[i]), v.v[kp++] = v.v[i]);
	D(!(v.n = kp) || v.n > UINT32_MAX,
	  v.n ? "too many bundle entries" : "no files to pack");
	for (i = 0; i < v.n; i++) {
		p = v.v[i];
		D(lstat(p, &st) < 0 || st.st_size < 0, "lstat %s:", p);
		pl = strlen(p), sz = (size_t)st.st_size, putbe(eh, 2, pl);
		putbe(eh + 2, 4, (unsigned)(st.st_mode & 0777));
		putbe(eh + 6, 8, sz);
		D(!(f = fopen(p, "rb")), "open %s:", p);
		buf = emalloc(sz ? sz : 1);
		D((sz && fread(buf, 1, sz, f) != sz) || fgetc(f) != EOF ||
		          ferror(f),
		  "read %s:", p);
		fclose(f), SB(eh, MK4B_ENT), SB(p, pl), SB(buf, sz), free(buf);
	}
	D(!raw.len || raw.len > (uint64_t)ULONG_MAX,
	  "invalid bundle payload size");
	mak4_sha256_bytes(raw.data, raw.len, h);
	cl = compressBound((uLong)raw.len), out = emalloc(52 + (size_t)cl);
	D(compress2(out + 52, &cl, (const Bytef *)raw.data, (uLong)raw.len,
	            Z_DEFAULT_COMPRESSION) != Z_OK,
	  "compress2 failed");
	memcpy(out, "MK4B", 4), putbe(out + 4, 4, MK4B_VER);
	for (i = 0; i < 32; i++)
		out[8 + i] = (unsigned char)((HV(h[2 * i]) << 4) |
		                             HV(h[2 * i + 1]));
	putbe(out + 40, 8, raw.len), putbe(out + 48, 4, v.n);
	D(mak4_write_atomic(av[1], out, 52 + (size_t)cl, 0644) < 0,
	  "write %s:", av[1]);
	return 0;
}
