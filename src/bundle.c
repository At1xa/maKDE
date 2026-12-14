/* Self-extracting runtime bundle stored in __DATA,__mak4bundle. */
#define _DARWIN_C_SOURCE
#include <CommonCrypto/CommonDigest.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mach-o/getsect.h>
#include <mach-o/ldsyms.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include <zlib.h>
#include "bundle.h"
#include "digest.h"
#include "util.h"
#define S(a, b) (!strcmp((a), (b)))
#define F(b, ...) (snprintf((b), sizeof(b), __VA_ARGS__) >= (int)sizeof(b))
#define UN(p, d, l) ((l) && !strncmp(p, d, l) && (!(p)[l] || (p)[l] == '/'))
#define W(c, x) ((c) ? (void)(x) : (void)0)
#define I(c, ...)            \
        if (c) {             \
                __VA_ARGS__; \
        }
static int
mkdir_p_local(const char *path)
{
	char b[PATH_MAX], *p;
	struct stat st;
	I(!path || !*path || F(b, "%s", path), return -1);
	for (p = b + (b[0] == '/'); *p; p++) {
		if (*p != '/')
			continue;
		*p = 0;
		if (mkdir(b, 0755) < 0 &&
		    (errno != EEXIST || stat(b, &st) < 0 ||
		     !S_ISDIR(st.st_mode)))
			return -1;
		*p = '/';
	}
	if (mkdir(b, 0755) < 0 &&
	    (errno != EEXIST || stat(b, &st) < 0 || !S_ISDIR(st.st_mode)))
		return -1;
	return 0;
}
static int
rok(const char *d, const char *r, const char *h)
{
	char *t = mak4_dir_exists(d) ? read_text(r) : 0;
	int ok = t && !strncmp(t, h, 64) &&
	         (!t[64] || (t[64] == '\n' && !t[65]));
	free(t);
	return ok;
}
static int
walk(const unsigned char *r, uint64_t rl, uint32_t c, const char *st)
{
	char p[PATH_MAX], *sl;
	uint64_t o = 0, ds;
	uint32_t i, m;
	uint16_t pl;
	for (i = 0; i < c; i++, o += pl + ds) {
		I(!st && o + MK4B_ENT > rl, return -1);
		pl = MK4B_G16(r + o);
		m = MK4B_G32(r + o + 2) & 0777;
		ds = MK4B_G64(r + o + 6);
		o += MK4B_ENT;
		I(!st, I(!pl || pl > rl - o || ds > rl - o - pl ||
		                 !mk4b_relpath_ok((const char *)(r + o), pl),
		         return -1);
		  continue);
		I(F(p, "%s/%.*s", st, pl, (const char *)(r + o)), return -1);
		if ((sl = strrchr(p, '/')) && sl != p) {
			*sl = 0;
			if (mkdir_p_local(p) < 0)
				return -1;
			*sl = '/';
		}
		I(mak4_write_atomic(p, r + o + pl, (size_t)ds, m ? m : 0644) <
		          0,
		  return -1);
	}
	return !st && o != rl ? -1 : 0;
}
int
mak4_bundle_extract(char *out, size_t size)
{
	const unsigned char *s;
	unsigned char *raw;
	unsigned long sz = 0, dl, rl, i, j, np, cl, l;
	unsigned c;
	char h[65], g[65], ca[PATH_MAX], tg[PATH_MAX], rd[PATH_MAX],
		st[PATH_MAX], sr[PATH_MAX], rn[64];
	char bd[66], ch[PATH_MAX], re[PATH_MAX], pb[4096], *sl;
	const char *e;
	struct kinfo_proc *pl;
	struct vec v;
	int pr = 0, rc, er, u, hr;
	I(!out || !size, return -1);
	s = getsectiondata(&_mh_execute_header, "__DATA", "__mak4bundle", &sz);
	I(!s || !sz, return 0);
	I(sz < 52 || memcmp(s, "MK4B", 4) || MK4B_G32(s + 4) != 1, return -1);
	mak4_digest_hex(s + 8, 32, h);
	rl = MK4B_G64(s + 40);
	c = MK4B_G32(s + 48);
	I(!rl || rl > MK4B_MAX || !c, return -1);
	if ((e = getenv("MAK4_RUNTIME_DIR")) && *e) {
		I(F(tg, "%s", e), return -1);
		mak4_strip_slashes(tg);
		I(S(tg, "/") || F(ca, "%s", tg), return -1);
		sl = strrchr(ca, '/');
		sl ? (void)(sl[sl == ca ? 1 : 0] = 0) : (void)F(ca, ".");
	} else {
		rc = (e = getenv("HOME")) && *e ?
		             F(ca, "%s/Library/Caches/mak4", e) :
		     (e = getenv("TMPDIR")) && *e ?
		             (F(st, "%s", e) || (mak4_strip_slashes(st),
		                                 F(ca, "%s/mak4-cache", st))) :
		             F(ca, "/tmp/mak4-cache");
		I(rc || F(rn, "runtime-%.16s", h) || F(tg, "%s/%s", ca, rn),
		  return -1);
		pr = 1;
	}
	I(F(rd, "%s/.ready", tg), return -1);
	I(rok(tg, rd, h), goto done);
	I(F(st, "%s/.stage.%.16s.%d", ca, h, (int)getpid()) ||
	          F(sr, "%s/.ready", st) || !(raw = malloc(rl)),
	  return -1);
	dl = rl;
	rc = uncompress(raw, &dl, s + 52, sz - 52) != Z_OK || dl != rl;
	W(!rc, mak4_sha256_bytes(raw, rl, g));
	rc = rc || !S(g, h) || walk(raw, rl, c, 0) ? -1 : 0;
	W(!rc,
	  (rc = mkdir_p_local(ca) < 0 ?
	                -1 :
	                (mak4_remove_tree(st, 0),
	                 mkdir(st, 0755) < 0 ? -1 : walk(raw, rl, c, st))));
	free(raw);
	snprintf(bd, 66, "%s\n", h);
	I(rc < 0 || mak4_write_atomic(sr, bd, 65, 0644) < 0,
	  return mak4_remove_tree(st, 0), -1);
	I(rename(st, tg) < 0, er = errno; mak4_remove_tree(st, 0);
	  I((er != EEXIST && er != ENOTEMPTY && er != ENOTDIR) ||
	            !rok(tg, rd, h),
	    return -1);
	  goto done);
	if (pr && !mak4_list_entries(ca, &v, 0)) {
		for (pl = mak4_processes(&np), i = 0; i < v.n; i++) {
			I(!mak4_starts(v.v[i], "runtime-") || S(v.v[i], rn) ||
			          F(ch, "%s/%s", ca, v.v[i]),
			  continue);
			cl = strlen(ch), hr = realpath(ch, re) != 0,
			l = hr ? strlen(re) : 0;
			for (u = j = 0; j < np && !u; j++)
				u = mak4_proc_path(pl[j].kp_proc.p_pid, pb,
				                   4096) &&
				    (UN(pb, ch, cl) || (hr && UN(pb, re, l)));
			W(!u, mak4_remove_tree(ch, 0));
		}
		free(pl);
		vfree(&v);
	}
done:
	return snprintf(out, size, "%s", tg) < (int)size ? 1 : -1;
}
