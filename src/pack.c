/* Pack runtime files into a deterministic LZFSE-compressed bundle. */
#define _DARWIN_C_SOURCE
#include <CommonCrypto/CommonDigest.h>
#include <compression.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "bundle.h"
#include "digest.h"
#include "util.h"
#define HV(c) ((c) >= 'a' ? (c) - 'a' + 10 : (c) - '0')
#define S(a, b) (!strcmp((a), (b)))
#define W(c, x) ((c) ? (void)(x) : (void)0)
#define D(c, ...) W(c, die(__VA_ARGS__))
#define I(c, ...)            \
        if (c) {             \
                __VA_ARGS__; \
        }
char *argv0 = "mkd-pack";
static void
putbe(unsigned char *p, int n, uint64_t v)
{
	while (n--) {
		p[n] = (unsigned char)v;
		v >>= 8;
	}
}
static void
collect(struct vec *out, const char *p)
{
	char r[PATH_MAX], ch[PATH_MAX];
	const char *s = p, *sl, *b;
	struct stat st;
	struct vec k;
	size_t l, i;
	while (s && s[0] == '.' && s[1] == '/')
		s += 2;
	for (l = s ? strlen(s) : 0; l > 0 && s[l - 1] == '/'; l--)
		;
	D(!s || l >= PATH_MAX || !mk4b_relpath_ok(s, l),
	  "invalid bundle path: %s", p);
	memcpy(r, s, l), r[l] = 0, sl = strrchr(r, '/'), b = sl ? sl + 1 : r;
	I(S(b, ".DS_Store"), return);
	D(lstat(r, &st) < 0, "lstat %s:", r);
	I(!S_ISDIR(st.st_mode), W(S_ISREG(st.st_mode), vpush(out, r)); return);
	D(mkd_list_entries(r, &k, 0) < 0, "opendir %s:", r);
	for (i = 0; i < k.n; i++) {
		D(snprintf(ch, PATH_MAX, "%s/%s", r, k.v[i]) >= PATH_MAX,
		  "path too long: %s/%s", r, k.v[i]);
		collect(out, ch);
	}
	vfree(&k);
}
int
main(int ac, char **av)
{
	struct vec v = { 0 };
	struct mkd_sb raw = { 0 };
	struct stat st;
	unsigned char eh[MK4B_ENT], *out, *buf;
	char h[65];
	const char *p;
	size_t i, kp = 0, pl, sz, cap, cl;
	FILE *f;
	I(ac < 3, return fputs("usage: mkd-pack OUTPUT PATH...\n", stderr),
	  2);
	for (i = 2; (int)i < ac; i++)
		collect(&v, av[i]);
	qsort(v.v, v.n, sizeof(*v.v), mkd_name_cmp);
	for (i = 0; i < v.n; i++)
		W(!kp || !S(v.v[kp - 1], v.v[i]), v.v[kp++] = v.v[i]);
	D(!(v.n = kp) || v.n > UINT32_MAX,
	  v.n ? "too many bundle entries" : "no files to pack");
	for (i = 0; i < v.n; i++) {
		p = v.v[i];
		D(lstat(p, &st) < 0 || st.st_size < 0, "lstat %s:", p);
		pl = strlen(p);
		sz = (size_t)st.st_size;
		putbe(eh, 2, pl);
		putbe(eh + 2, 4, (unsigned)(st.st_mode & 0777));
		putbe(eh + 6, 8, sz);
		D(!(f = fopen(p, "rb")), "open %s:", p);
		buf = emalloc(sz ? sz : 1);
		D((sz && fread(buf, 1, sz, f) != sz) || fgetc(f) != EOF ||
		          ferror(f),
		  "read %s:", p);
		fclose(f);
		mkd_sb_add(&raw, eh, MK4B_ENT);
		mkd_sb_add(&raw, p, pl);
		mkd_sb_add(&raw, buf, sz);
		free(buf);
	}
	D(!raw.len || raw.len > MK4B_MAX, "invalid bundle payload size");
	mkd_sha256_bytes(raw.data, raw.len, h);
	cap = raw.len + (raw.len / 8) + 4096;
	out = emalloc(MK4B_HDR + cap);
	cl = compression_encode_buffer(out + MK4B_HDR, cap,
	                               (const uint8_t *)raw.data, raw.len,
	                               NULL, COMPRESSION_LZFSE);
	D(!cl, "compression_encode_buffer failed");
	memcpy(out, "MK4B", 4);
	putbe(out + 4, 4, MK4B_VER);
	for (i = 0; i < 32; i++)
		out[8 + i] = (unsigned char)((HV(h[2 * i]) << 4) |
		                             HV(h[2 * i + 1]));
	putbe(out + 40, 8, raw.len);
	putbe(out + 48, 4, v.n);
	D(mkd_write_atomic(av[1], out, MK4B_HDR + cl, 0644) < 0,
	  "write %s:", av[1]);
	return 0;
}
