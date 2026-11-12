/* Self-extracting runtime bundle stored in __DATA,__mkdbundle. */
#define _DARWIN_C_SOURCE
#include <CommonCrypto/CommonDigest.h>
#include <compression.h>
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
rok(const char *d, const char *r, const char *h)
{
	char *t = mkd_dir_exists(d) ? read_text(r) : 0;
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
			if (mkd_mkdir_p(p) < 0)
				return -1;
			*sl = '/';
		}
		I(mkd_write_atomic(p, r + o + pl, (size_t)ds, m ? m : 0644) <
		          0,
		  return -1);
	}
	return !st && o != rl ? -1 : 0;
}
int
mk4b_validate_and_unpack(const unsigned char *s, size_t sz, const char *st,
                         char hex_out[65])
{
	unsigned char *raw;
	unsigned long dl, rl;
	unsigned c;
	char h[65], g[65];
	int rc;

	if (!s || sz < MK4B_HDR || memcmp(s, "MK4B", 4) ||
	    MK4B_G32(s + 4) != MK4B_VER)
		return -1;
	mkd_digest_hex(s + 8, 32, h);
	if (hex_out)
		memcpy(hex_out, h, 65);
	rl = MK4B_G64(s + 40);
	c = MK4B_G32(s + 48);
	if (!rl || rl > MK4B_MAX || !c || !(raw = malloc(rl + 1)))
		return -1;
	dl = compression_decode_buffer(raw, rl + 1, s + MK4B_HDR,
	                               sz - MK4B_HDR, NULL, COMPRESSION_LZFSE);
	rc = dl != rl;
	W(!rc, mkd_sha256_bytes(raw, rl, g));
	rc = rc || !S(g, h) || walk(raw, rl, c, 0) ? -1 : 0;
	if (!rc && st && *st) {
		mkd_remove_tree(st, 0);
		if (mkdir(st, 0755) < 0 || walk(raw, rl, c, st) < 0) {
			mkd_remove_tree(st, 0);
			rc = -1;
		}
	}
	free(raw);
	return rc;
}
void
mkd_bundle_prune(const char *ca, const char *rn)
{
	struct vec v = { 0 }, paths = { 0 };
	struct kinfo_proc *pl;
	char ch[PATH_MAX], re[PATH_MAX], pb[4096];
	size_t i, j, np = 0, cl, l;
	int u, hr;

	if (!ca || !*ca || mkd_list_entries(ca, &v, 0) < 0)
		return;
	for (i = 0; i < v.n; i++)
		if (mkd_starts(v.v[i], "runtime-") && (!rn || !S(v.v[i], rn)))
			break;
	if (i == v.n) {
		vfree(&v);
		return;
	}
	pl = mkd_processes(&np);
	for (j = 0; j < np; j++)
		if (pl[j].kp_eproc.e_ucred.cr_uid == getuid() &&
		    mkd_proc_path(pl[j].kp_proc.p_pid, pb, sizeof(pb)))
			vpush(&paths, pb);
	free(pl);
	for (i = 0; i < v.n; i++) {
		I(!mkd_starts(v.v[i], "runtime-") || (rn && S(v.v[i], rn)) ||
		          F(ch, "%s/%s", ca, v.v[i]),
		  continue);
		cl = strlen(ch);
		hr = realpath(ch, re) != 0;
		l = hr ? strlen(re) : 0;
		for (u = 0, j = 0; j < paths.n && !u; j++)
			u = UN(paths.v[j], ch, cl) ||
			    (hr && UN(paths.v[j], re, l));
		W(!u, mkd_remove_tree(ch, 0));
	}
	vfree(&paths);
	vfree(&v);
}
int
mkd_bundle_extract(char *out, size_t size)
{
	const unsigned char *s;
	unsigned long sz = 0, rl;
	unsigned c;
	char h[65], ca[PATH_MAX], tg[PATH_MAX], rd[PATH_MAX], st[PATH_MAX],
		sr[PATH_MAX], rn[64], bd[66], *sl;
	const char *e;
	int pr = 0, rc, er;
	I(!out || !size, return -1);
	s = getsectiondata(&_mh_execute_header, "__DATA", "__mkdbundle", &sz);
	I(!s || !sz, return 0);
	I(sz < MK4B_HDR || memcmp(s, "MK4B", 4) || MK4B_G32(s + 4) != MK4B_VER,
	  return -1);
	mkd_digest_hex(s + 8, 32, h);
	rl = MK4B_G64(s + 40);
	c = MK4B_G32(s + 48);
	I(!rl || rl > MK4B_MAX || !c, return -1);
	if ((e = getenv("MKD_RUNTIME_DIR")) && *e) {
		I(F(tg, "%s", e), return -1);
		mkd_strip_slashes(tg);
		I(S(tg, "/") || F(ca, "%s", tg), return -1);
		sl = strrchr(ca, '/');
		sl ? (void)(sl[sl == ca ? 1 : 0] = 0) : (void)F(ca, ".");
	} else {
		if ((e = getenv("HOME")) && *e)
			rc = F(ca, "%s/Library/Caches/makde", e);
		else
			rc = F(ca, "%s/mkd-cache", mkd_tmpdir(st, sizeof(st)));
		I(rc || F(rn, "runtime-%.16s", h) || F(tg, "%s/%s", ca, rn),
		  return -1);
		pr = 1;
	}
	I(F(rd, "%s/.ready", tg), return -1);
	I(rok(tg, rd, h), goto done);
	I(F(st, "%s/.stage.%.16s.%d", ca, h, (int)getpid()) ||
	          F(sr, "%s/.ready", st),
	  return -1);
	I(mkd_mkdir_p(ca) < 0 || mk4b_validate_and_unpack(s, sz, st, 0) < 0,
	  return -1);
	snprintf(bd, 66, "%s\n", h);
	I(mkd_write_atomic(sr, bd, 65, 0644) < 0,
	  return mkd_remove_tree(st, 0), -1);
	if (rename(st, tg) < 0) {
		er = errno;
		if ((er == EEXIST || er == ENOTEMPTY || er == ENOTDIR) &&
		    rok(tg, rd, h)) {
			mkd_remove_tree(st, 0);
			goto done;
		}
		if (er == EEXIST || er == ENOTEMPTY || er == ENOTDIR) {
			mkd_remove_tree(tg, 0);
			if (!rename(st, tg))
				goto done_prune;
		}
		mkd_remove_tree(st, 0);
		return -1;
	}
done_prune:
	if (pr)
		mkd_bundle_prune(ca, rn);
done:
	return snprintf(out, size, "%s", tg) < (int)size ? 1 : -1;
}
