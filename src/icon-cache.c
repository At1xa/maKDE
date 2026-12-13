#define _DARWIN_C_SOURCE
#include <CommonCrypto/CommonDigest.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/clonefile.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>
#include <zlib.h>
#include "asset-path.h"
#include "digest.h"
#include "icon-bitmap.h"
#include "kde-core.h"
#include "util.h"
#include "icon-cache.h"
#include "image.h"
#include "objc.h"
#define STORE "/Library/Caches/com.apple.iconservices.store"
#define PM PATH_MAX
#define ESZ MAK4_ICON_ERRSZ
#define EQ(a, b) (!strcmp((a), (b)))
#define SN(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define JP(o, d, r) jpath((o), sizeof(o), (d), (r))
#define NP(a, b) norm_path((a), (b), sizeof(b))
#define RP(o, d, n) (SN((o), "%s/replacement/%s", (d), (n)) >= PM)
#define RX(r) (r).origin.x
#define RY(r) (r).origin.y
#define RW(r) (r).size.width
#define RH(r) (r).size.height
#define R4(r) RX(r), RY(r), RW(r), RH(r)
#define I(c, x) ((c) ? (void)(x) : (void)0)
#define SHA mak4_sha256_bytes
#define VA mak4_vec_add_unique
#define VH mak4_vec_has
#define ST(p) mak4_stat_is((p), 0)
#define BF mak4_icon_bytes_free
#define RD mak4_icon_read
#define RD0(p, b) mak4_icon_read((p), (b), 0, 0)
#define IBR mak4_icon_bitmap_read
#define AB mak4_image_alpha_bounds
#define CGR CGRectMake
#define CGE CGRectIsEmpty
#define NF AT_SYMLINK_NOFOLLOW
#define XTAG(p, a)                                                          \
        (getxattr((p), "org.mak4.icon-theme", xt, 64, 0, XATTR_NOFOLLOW) == \
                 64 &&                                                      \
         !memcmp(xt, (a), 64))
#define DTXT(o) ((o) ? mak4_utf8(MID((o), "description")) : "")
#define FURL(p) furl(p)
#define NICON(a, s)              \
        (ensure_icon_services(), \
         MSG1(id, MID(icls("ISIcon"), "alloc"), (s), id, (a)))
#define DIE(x, ...) I((x), die(__VA_ARGS__))
#define SUP(o, s) DIE(!(o) || !mak4_responds((o), (s)), "missing API: %s", (s))
#define GR(p, n, c)                                                   \
        ((p) = (n) < (c) ? (p) :                                      \
                           erealloc((p), ((c) = (c) ? (c) * 2 : 32) * \
                                                 sizeof(*(p))))
#define WT(f, ...)                              \
        (JP(fp, out, (f)), SN(ft, __VA_ARGS__), \
         DIE(mak4_write_text(fp, ft) < 0, "write %s:", fp))
#define SV(x) \
        I((x)->n > 1, qsort((x)->v, (x)->n, sizeof(*(x)->v), mak4_name_cmp))
#define RET(x, ...) \
        if (x)      \
        return errf(e, c, __VA_ARGS__)
#define CT(x)  \
        if (x) \
        continue
#define GT(x, l) \
        if (x)   \
        goto l
#define FG(x, l, ...)                    \
        if (x) {                         \
                errf(e, c, __VA_ARGS__); \
                goto l;                  \
        }
#define SFIND "findStoreUnitForIcon:descriptor:UUID:validationToken:"
#define SGEN "generateImageWithDescriptor:"
typedef struct mak4_icon_bytes Bytes;
typedef struct mak4_icon_bitmap Hdr;
struct rec {
	char nm[44], bef[65], aft[65];
	Bytes rep;
};
struct recs {
	struct rec *v;
	size_t n, cap;
};
struct fit {
	char mode[32], img[PM], tgt[PM];
};
struct cidx {
	struct {
		char *dig;
		struct vec nms;
	} *v;
	size_t n, cap;
};
struct prof {
	struct {
		int w, h, s;
		CGRect r;
	} *v;
	size_t n;
};
struct bctx {
	char **av, *errs;
	int kind, flag;
	size_t *cnt;
	struct vec *live;
	const char **st;
};
static pthread_mutex_t clk = PTHREAD_MUTEX_INITIALIZER;
static struct vec clm;
static int is_loaded, ak_loaded;
static int errf(char *, size_t, const char *, ...)
	__attribute__((format(printf, 3, 4)));
static int
errf(char *e, size_t c, const char *f, ...)
{
	char b[ESZ];
	va_list ap;
	va_start(ap, f), vsnprintf(e && c ? e : b, e && c ? c : ESZ, f, ap);
	return va_end(ap), e ? -1 : (die("%s", b), -1);
}
static void
ensure_icon_services(void)
{
	if (is_loaded)
		return;
	DIE(!dlopen("/System/Library/PrivateFrameworks/IconServices.framework/"
	            "IconServices",
	            RTLD_LAZY),
	    "load IconServices failed");
	is_loaded = 1;
}
static void
ensure_appkit(void)
{
	if (ak_loaded)
		return;
	dlopen("/System/Library/Frameworks/AppKit.framework/AppKit",
	       RTLD_LAZY);
	ak_loaded = 1;
}
static id
icls(const char *n)
{
	id c;
	ensure_icon_services();
	c = CLS(n);
	return DIE(!c, "missing class: %s", n), c;
}
static id
furl(const char *p)
{
	id c = icls("NSURL");
	return MSG1(id, c, "fileURLWithPath:", id, STR(p));
}
static void
add_v(struct vec *d, const struct vec *s)
{
	size_t i;
	for (i = 0; s && i < s->n; i++)
		VA(d, s->v[i]);
}
static int
rcmp(const void *a, const void *b)
{
	return strcmp(((const struct rec *)a)->nm,
	              ((const struct rec *)b)->nm);
}
static void
jpath(char *o, size_t c, const char *d, const char *r)
{
	size_t l = strlen(d);
	while (l > 1 && d[l - 1] == '/')
		l--;
	DIE((unsigned)snprintf(o, c, "%.*s/%s",
	                       (int)(l == 1 && *d == '/' ? 0 : l), d, r) >= c,
	    "path too long");
}
static void
norm_path(const char *p, char *o, size_t c)
{
	char j[PM * 2], cwd[PM];
	size_t of[512], dp = 0, pos = 0, l;
	const char *s = p, *e;
	I(!p || *p != '/', (DIE(!getcwd(cwd, PM), "getcwd:"),
	                    s = !p || !*p ? cwd : (JP(j, cwd, p), j)));
	for (; *(s += strspn(s, "/")); s += l) {
		e = strchr(s, '/'), l = e ? (size_t)(e - s) : strlen(s);
		if (l == 2 && s[0] == '.' && s[1] == '.')
			I(dp, pos = of[--dp]);
		else if (l != 1 || *s != '.')
			DIE(dp >= 512 || pos + 1 + l >= c, "path too long"),
				of[dp++] = pos, o[pos++] = '/',
				memcpy(o + pos, s, l), pos += l;
	}
	DIE(!pos && c < 2, "path too long"), I(!pos, o[pos++] = '/'),
		o[pos] = 0;
}
static int
valid_nm(const char *s)
{
	size_t i;
	if (!s || strlen(s) != 43 || !EQ(s + 36, ".isdata"))
		return 0;
	for (i = 0; i < 36; i++)
		if (i > 7 && i < 24 && i % 5 == 3 ?
		            s[i] != '-' :
		            !strchr("0123456789ABCDEF", s[i]))
			return 0;
	return 1;
}
static int
brole(const char *p)
{
	const char *s = strrchr(p, '/'), *q;
	ptrdiff_t n;
	for (q = s; s && q > p && q[-1] != '/'; q--)
		;
	n = s ? s - q : 0;
	return n == 8 && !memcmp(q, "original", 8)      ? 1 :
	       n == 11 && !memcmp(q, "replacement", 11) ? 2 :
	                                                  0;
}
void
mak4_icon_bytes_free(Bytes *b)
{
	free(b->data), b->data = 0, b->len = 0;
}
int
mak4_icon_read(const char *p, Bytes *o, char *e, size_t c)
{
	char gz[PM], *d;
	int gze, fd;
	size_t sl = strlen(p), pos = 0, sz;
	ssize_t n;
	struct stat st;
	unsigned char *buf;
	o->data = 0, o->len = 0, gze = sl >= 3 && EQ(p + sl - 3, ".gz");
	RET(SN(gz, gze ? "%s" : "%s.gz", p) >= PM, "path too long");
	if (brole(p) && (gze || (!ST(p) && ST(gz))))
		return !(d = kde_read_gz(gz, 32u << 20, &o->len)) ?
		               errf(e, c, "bad: %s", gz) :
		               (o->data = (unsigned char *)d, 0);
	RET((fd = open(p, O_RDONLY | O_CLOEXEC)) < 0, "open %s", p);
	if (fstat(fd, &st) || st.st_size < 0 ||
	    (uint64_t)st.st_size > (32u << 20))
		return close(fd), errf(e, c, "bad size: %s", p);
	for (sz = (size_t)st.st_size, buf = emalloc(sz ? sz : 1); pos < sz;) {
		CT((n = read(fd, buf + pos, sz - pos)) < 0 && errno == EINTR);
		if (n <= 0)
			return free(buf), close(fd), errf(e, c, "read %s", p);
		pos += (size_t)n;
	}
	return close(fd), o->data = buf, o->len = sz, 0;
}
static int
comp_hfs(const char *p, char *e, size_t c)
{
	char t[PM], *av[5] = { "/usr/bin/ditto", "--hfsCompression", 0, t, 0 };
	av[2] = (char *)p;
	RET(SN(t, "%s.compressed", p) >= PM, "path too long");
	if (mak4_run(av, -1, -1) || rename(t, p))
		return unlink(t), errf(e, c, "compress %s", p);
	return 0;
}
int
mak4_icon_write(const char *p, const unsigned char *d, size_t n, char *e,
                size_t c)
{
	char t[PM], oth[PM], sum[65];
	int role = brole(p), rp = role == 2, fd, ok = 0;
	gzFile f;
	if (!role)
		return (fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
		                  0666)) < 0 ?
		               errf(e, c, "write %s", p) :
		               (ok = !mak4_write_all(fd, d, n),
		                !close(fd) && ok ? 0 :
		                                   errf(e, c, "write %s", p));
	RET(SN(t, "%s.XXXXXX", p) >= PM || SN(oth, "%s.gz", p) >= PM, "long");
	RET((fd = mkstemp(t)) < 0, "mkstemp %s", p);
	if (rp)
		SHA(d, n, sum),
			ok = !mak4_write_all(fd, d, n) && !fchmod(fd, 0644) &&
			     !fsetxattr(fd, "org.mak4.icon-theme", sum, 64, 0,
			                0),
			ok = !close(fd) && ok;
	else if ((f = gzdopen(fd, "wb6")))
		ok = gzwrite(f, n ? (const void *)d : "", (unsigned)n) ==
		     (int)n,
		ok = gzclose(f) == Z_OK && ok;
	else
		close(fd);
	if (!ok || rename(t, rp ? p : oth))
		return unlink(t), errf(e, c, "finish %s", p);
	return unlink(rp ? oth : p), rp ? comp_hfs(p, e, c) : 0;
}
static int
fsha(const char *p, char s[65], char *e, size_t c)
{
	char gz[PM];
	struct stat st;
	size_t sl = strlen(p);
	int gze = sl >= 3 && EQ(p + sl - 3, ".gz");
	Bytes b;
	if (gze || (brole(p) && !ST(p) && SN(gz, "%s.gz", p) < PM && ST(gz)))
		return RD(p, &b, e, c) < 0 ?
		               -1 :
		               (SHA(b.data, b.len, s), BF(&b), 0);
	RET(stat(p, &st) < 0, "open %s", p);
	RET(st.st_size < 0 || (uint64_t)st.st_size > (32u << 20),
	    "bad size: %s", p);
	return mak4_file_digest(p, MAK4_SHA256, s) < 0 ?
	               errf(e, c, "read %s", p) :
	               0;
}
static void
read_excl(const char *d, struct vec *v)
{
	char p[PM], t[128];
	FILE *f;
	if (JP(p, d, "exclude.txt"), !(f = fopen(p, "r")))
		return;
	while (fscanf(f, "%127s", t) == 1)
		VA(v, t);
	fclose(f);
}
static unsigned char *
cache_px(const Bytes *b, Hdr *ho, CGRect *bo, int ma)
{
	Hdr h = { 0 };
	size_t w, ht, n;
	unsigned char *px;
	DIE(!IBR(b->data, b->len, &h), "bad cache header"), I(ho, *ho = h);
	w = h.width * h.scale, ht = h.height * h.scale, n = w * ht * 4;
	px = emalloc(n);
	DIE(!mak4_icon_bitmap_rgba8(b->data, b->len, px, n), "bad pixels");
	return !bo ? px :
	             (*bo = AB(px, (int)w, (int)ht, ma), free(px), (void *)0);
}
static Bytes
repaint(const Bytes *old, CGImageRef img, const CGRect *tgt, const CGRect *bd,
        int rnd, int crop, CGRect *pl)
{
	Hdr h = { 0 };
	Bytes o;
	int w, ht, f16;
	CGColorSpaceRef cs;
	CGContextRef cx;
	double iw = CGImageGetWidth(img), ih = CGImageGetHeight(img);
	double k, px, py;
	CGRect s, d, dr;
	CGBitmapInfo bi;
	DIE(!IBR(old->data, old->len, &h), "bad cache header");
	o = (Bytes){ ecalloc(old->len, 1), old->len };
	w = (int)(h.width * h.scale), ht = (int)(h.height * h.scale);
	f16 = h.format == MAK4_ICON_RGBA16F;
	s = bd ? *bd : CGR(0, 0, iw, ih), d = tgt ? *tgt : CGR(0, 0, w, ht);
	k = fmin(RW(d) / RW(s), RH(d) / RH(s));
	px = RX(d) + (RW(d) - RW(s) * k) / 2.;
	py = RY(d) + (RH(d) - RH(s) * k) / 2.;
	I(rnd, (px = round(px), py = round(py)));
	I(pl, *pl = CGR(px, py, RW(s) * k, RH(s) * k));
	memcpy(o.data, old->data, h.offset);
	cs = CGColorSpaceCreateWithName(f16 ? kCGColorSpaceExtendedSRGB :
	                                      kCGColorSpaceSRGB);
	bi = kCGImageAlphaPremultipliedLast |
	     (f16 ? kCGBitmapFloatComponents | kCGBitmapByteOrder16Host : 0);
	cx = CGBitmapContextCreate(o.data + h.offset, (size_t)w, (size_t)ht,
	                           f16 ? 16 : 8, (size_t)w * (f16 ? 8 : 4), cs,
	                           bi);
	I(cs, CGColorSpaceRelease(cs)), DIE(!cx, "bitmap context");
	CGContextSetInterpolationQuality(cx, kCGInterpolationHigh);
	dr = CGR(px - RX(s) * k, ht - py - (ih - RY(s)) * k, iw * k, ih * k);
	CGContextDrawImage(cx, dr, img);
	if (crop && bd && tgt) {
		CGImageRef cr = CGImageCreateWithImageInRect(img, s);
		DIE(!cr, "crop body failed");
		CGContextSetBlendMode(cx, kCGBlendModeCopy);
		dr = CGR(px, ht - py - RH(s) * k, RW(s) * k, RH(s) * k);
		CGContextDrawImage(cx, dr, cr), CGImageRelease(cr);
	}
	return CGContextRelease(cx), o;
}
static struct vec *
idx_get(struct cidx *x, const char *dig, int add)
{
	size_t lo = 0, hi = x->n, m;
	int c;
	if (!dig || !*dig)
		return 0;
	while (lo < hi) {
		m = lo + (hi - lo) / 2, c = strcmp(x->v[m].dig, dig);
		if (!c)
			return &x->v[m].nms;
		*(c < 0 ? &lo : &hi) = c < 0 ? m + 1 : m;
	}
	if (!add)
		return 0;
	GR(x->v, x->n, x->cap);
	I(lo < x->n,
	  memmove(x->v + lo + 1, x->v + lo, (x->n - lo) * sizeof(*x->v)));
	x->v[lo].dig = copy_string(dig);
	memset(&x->v[lo].nms, 0, sizeof(x->v[lo].nms));
	return &x->v[lo].nms + (x->n++, 0);
}
static void
idx_rw(struct cidx *o, int fr)
{
	const char *p, *nl, *ld, *bm;
	char dig[256] = "", ln[1024];
	size_t i, l;
	void *pl;
	if (fr) {
		for (i = 0; i < o->n; i++)
			free(o->v[i].dig), vfree(&o->v[i].nms);
		return free(o->v), (void)memset(o, 0, sizeof(*o));
	}
	memset(o, 0, sizeof(*o));
	pl = objc_autoreleasePoolPush();
	p = DTXT(MID(icls("ISIconCache"), "defaultIconCache"));
	while (*p) {
		nl = strchr(p, '\n'), l = nl ? (size_t)(nl - p) : strlen(p);
		l -= l && p[l - 1] == '\r', l = l < 1024 ? l : 1023;
		memcpy(ln, p, l), ln[l] = 0, p = nl ? nl + 1 : p + strlen(p);
		if (mak4_starts(ln, "Item ["))
			*dig = 0;
		else if (ld = ln + strspn(ln, " \t"),
		         mak4_starts(ld, "UUID: "))
			SN(dig, "%s", ld + 6);
		else
			I(*dig && (bm = strstr(ln, "Bitmap filename: ")),
			  VA(idx_get(o, dig, 1), bm + 17));
	}
	objc_autoreleasePoolPop(pl);
}
static id
gen_img(id ic, int sz, double sc, int app, int sel, long bg, id *dout)
{
	id d = MSG2(id, MID(icls("ISImageDescriptor"), "alloc"),
	            "initWithSize:scale:", CGSize, CGSizeMake(sz, sz), double,
	            sc),
	   im;
	MV1(d, "setAppearance:", long, (long)app);
	MV1(d, "setSelectedVariant:", BOOL, (BOOL)sel);
	I(bg, MV1(d, "setBackgroundStyle:", long, bg));
	im = MSG1(id, ic, "imageForDescriptor:", id, d);
	I(!im || MB(im, "placeholder"), im = MSG1(id, ic, SGEN, id, d));
	return dout ? (*dout = d, im) : (MV(d, "release"), im);
}
static void
cache_names(id ic, int warm, const long *bgs, size_t nbg, struct vec *o)
{
	static const int szs[10] = {
		16, 18, 24, 32, 48, 64, 96, 128, 256, 512
	};
	id ca = MID(icls("ISIconCache"), "defaultIconCache"), d, im, u, tk;
	struct cidx idx;
	size_t k;
	char nm[64];
	void *pl;
	memset(o, 0, sizeof(*o)), SUP(ic, SGEN), SUP(ca, SFIND);
	for (k = 0; warm && k < nbg * 120; k++) {
		pl = objc_autoreleasePoolPush(), d = u = tk = nil;
		im = gen_img(ic, szs[(k / 2) % 10], (k & 1) ? 2. : 1.,
		             (int)((k / 40) % 3), (int)((k / 20) % 2),
		             bgs[k / 120], &d);
		DIE(!im || MB(im, "placeholder"), "placeholder icon refused");
		I(MSG4(BOOL, ca, SFIND, id, ic, id, d, id *, &u, id *, &tk) &&
		          u,
		  (SN(nm, "%s.isdata", DTXT(u)), VA(o, nm)));
		MV(d, "release"), objc_autoreleasePoolPop(pl);
	}
	idx_rw(&idx, 0), add_v(o, idx_get(&idx, DTXT(MID(ic, "digest")), 0));
	idx_rw(&idx, 1), SV(o);
}
static void
recs_free(struct recs *rs)
{
	size_t i;
	for (i = 0; i < rs->n; i++)
		BF(&rs->v[i].rep);
	free(rs->v), memset(rs, 0, sizeof(*rs));
}
static void
recs_put(struct recs *l, const char *nm, const char *bef, unsigned char *d,
         size_t n)
{
	struct rec *r;
	DIE(strlen(nm) >= 44 || strlen(bef) != 64, "bad backup entry");
	GR(l->v, l->n, l->cap), r = &l->v[l->n++];
	SN(r->nm, "%s", nm), SN(r->bef, "%s", bef), SHA(d, n, r->aft);
	r->rep = (Bytes){ d, n };
}
static int
read_recs(const char *d, struct recs *o, char *e, size_t c)
{
	char p[PM], nm[128], bef[128], aft[128];
	struct rec *r;
	FILE *f;
	int rc;
	memset(o, 0, sizeof(*o)), JP(p, d, "manifest.tsv");
	RET(!(f = fopen(p, "r")), "missing manifest.tsv");
	while ((rc = fscanf(f, "%127s", nm)) != EOF) {
		FG(rc != 1 || fscanf(f, "%127s%127s", bef, aft) != 2 ||
		           !valid_nm(nm) || strlen(bef) != 64 ||
		           strlen(aft) != 64 || o->n >= 999,
		   fail, "invalid manifest");
		GR(o->v, o->n, o->cap), r = &o->v[o->n++];
		memset(r, 0, sizeof(*r)), memcpy(r->nm, nm, 44);
		memcpy(r->bef, bef, 65), memcpy(r->aft, aft, 65);
	}
	FG(ferror(f) || !o->n, fail, "empty manifest");
	return fclose(f), 0;
fail:
	return fclose(f), recs_free(o), -1;
}
static void
save_bak(const char *out, struct recs *l)
{
	char rd[PM], od[PM], p[PM];
	FILE *f;
	size_t i;
	DIE(!l->n, "no cache entries");
	I(l->n > 1, qsort(l->v, l->n, sizeof(*l->v), rcmp));
	JP(rd, out, "replacement"), JP(od, out, "original");
	mkdir_p(rd), mak4_remove_tree(od, 0), chmod(out, 0700);
	for (i = 0; i < l->n; i++)
		JP(p, rd, l->v[i].nm), mak4_icon_write(p, l->v[i].rep.data,
		                                       l->v[i].rep.len, 0, 0);
	JP(p, out, "manifest.tsv"), DIE(!(f = fopen(p, "w")), "open %s:", p);
	for (i = 0; i < l->n; i++)
		fprintf(f, "%s\t%s\t%s\n", l->v[i].nm, l->v[i].bef,
		        l->v[i].aft);
	DIE(ferror(f) || fclose(f), "write %s", p);
	JP(p, out, ".compressed"), mak4_write_text(p, "");
}
static int
entry_st(const char *d, const struct rec *r, const char *p,
         const struct stat *st, char sum[65], char *e, size_t c)
{
	char rp[PM], xt[64];
	struct stat sr;
	if (XTAG(p, r->aft) && !RP(rp, d, r->nm) && !stat(rp, &sr) &&
	    sr.st_size == st->st_size &&
	    !memcmp(&sr.st_mtimespec, &st->st_mtimespec,
	            sizeof(sr.st_mtimespec)))
		return 2;
	return fsha(p, sum, e, c) < 0 ? -1 : EQ(sum, r->aft);
}
static int
icon_check(const char *d, int md, const struct vec *lv, size_t *out,
           const char **so, char *e, size_t c)
{
	struct recs rs;
	struct vec cov = { 0 };
	struct stat st;
	char p[PM], sum[65];
	const char *res;
	size_t i, g = 0, tot = 0;
	int es;
	I(out, *out = 0);
	if (read_recs(d, &rs, e, c) < 0)
		return so ? (*so = "invalid", 0) : -1;
	for (i = 0; i < rs.n; i++) {
		const struct rec *r = &rs.v[i];
		I(so && lv, VA(&cov, r->nm));
		CT(EQ(r->bef, r->aft));
		tot++, *sum = 0, JP(p, STORE, r->nm);
		if (lstat(p, &st) || !S_ISREG(st.st_mode)) {
			FG(!so && !md, fail, "evicted: %s", r->nm);
			g += (size_t)!so;
			continue;
		}
		GT((es = entry_st(d, r, p, &st, sum, e, c)) < 0, fail);
		FG(!so && (md ? (es > 0 || !EQ(sum, r->bef)) : es <= 0), fail,
		   "verify %s", r->nm);
		g += (size_t)(!so || es > 0);
	}
	recs_free(&rs);
	if (!so)
		return *out = g, 0;
	res = g == tot ? "applied" : g ? "partial" : "none";
	if (g == tot && lv && lv->n)
		for (read_excl(d, &cov), i = 0; i < lv->n; i++)
			I(!VH(&cov, lv->v[i]) &&
			          (JP(p, STORE, lv->v[i]), ST(p)),
			  (res = "partial", i = lv->n));
	return vfree(&cov), *so = res, 0;
fail:
	vfree(&cov), recs_free(&rs), I(out, *out = g);
	return so ? (*so = "invalid", 0) : -1;
}
static void
app_path(const char *arg, int req, char *o, size_t c)
{
	char cd[PM], pl[PM], rs[PM];
	const char *p = arg;
	size_t n;
	id f;
	*o = 0;
	if (!ST(arg)) {
		if (!*arg || *arg == '/')
			return DIE(req, "app not found: %s", arg);
		ensure_appkit();
		f = MSG1(id, mak4_ws(),
		         "URLForApplicationWithBundleIdentifier:", id,
		         STR(arg));
		if (!f)
			return DIE(req, "app not found: %s", arg);
		SN(cd, "%s", DTXT(MID(f, "path"))), p = cd;
	}
	if (!ST(p))
		return;
	if (!realpath(p, rs) || (n = strlen(rs)) >= c)
		return DIE(req, "resolve %s", p);
	memcpy(o, rs, n + 1), JP(pl, o, "Contents/Info.plist");
	I(n < 4 || !EQ(o + n - 4, ".app") || !ST(pl),
	  (*o = 0, DIE(req, "not a .app: %s", p)));
}
static id
target_icon(const char *t, int st)
{
	id ic = nil, pr;
	char a[PM], b[256];
	if (EQ(t, "folder")) {
		ic = NICON(STR("public.folder"), "initWithType:");
		if (st) {
			SN(a, "/tmp/foldericon-probe-XXXXXX");
			SUP(ic, "digest"), DIE(!mkdtemp(a), "mkdtemp:");
			pr = NICON(FURL(a), "initWithURL:");
			SN(b, "%s", pr ? DTXT(MID(pr, "digest")) : ""),
				rmdir(a);
			SN(a, "%s", DTXT(MID(ic, "digest")));
			DIE(!*a || !EQ(a, b), "folder mismatch"),
				MV(pr, "release");
		}
	} else if (mak4_starts(t, "type:"))
		ic = NICON(STR(t + 5), "initWithType:");
	else if (mak4_starts(t, "app:")) {
		if (app_path(t + 4, st, a, PM), !*a)
			return nil;
		ic = NICON(FURL(a), "initWithURL:");
	} else {
		if (!ST(t))
			return DIE(st, "not found: %s", t), nil;
		ic = NICON(FURL(t), "initWithURL:");
		DIE(ic && st &&
		            EQ(object_getClassName(ic), "ISGenericFolderIcon"),
		    "%s generic folder", t);
	}
	if (st)
		SUP(ic, "digest");
	else if (!ic || !mak4_responds(ic, "digest"))
		return I(ic, MV(ic, "release")), nil;
	return ic;
}
static void
target_names(const char *t, int w, struct cidx *x, struct vec *o)
{
	static const long bgs[2] = { 0, 1 };
	id ic;
	memset(o, 0, sizeof(*o));
	if (!w && x)
		return I((ic = target_icon(t, 0)),
		         (add_v(o, idx_get(x, DTXT(MID(ic, "digest")), 0)),
		          MV(ic, "release"))),
		       SV(o);
	ic = target_icon(t, 1);
	cache_names(ic, w > 0, bgs, (size_t)(w ? w : 1), o);
	MV(ic, "release");
}
static int
read_fit(const char *d, struct fit *o, int st)
{
	char p[PM], raw[PM], leg[PM], j[PM * 2];
	const char *rt = getenv("MAK4_ROOT"), *ap;
	FILE *f;
	memset(o, 0, sizeof(*o)), JP(p, d, "fit.txt"), f = fopen(p, "r");
	if (!f || !fgets(o->mode, sizeof(o->mode), f) || !fgets(raw, PM, f))
		return I(f, fclose(f)), DIE(st, "missing fit.txt"), -1;
	mak4_chomp(o->mode), mak4_chomp(raw);
	I(!fgets(o->tgt, PM, f), *o->tgt = 0);
	mak4_chomp(o->tgt), fclose(f), I(!*o->tgt, SN(o->tgt, "folder"));
	ap = mak4_asset_path(raw, leg, PM);
	if (*ap != '/' && rt && *rt)
		JP(j, rt, ap), NP(j, o->img);
	else
		NP(ap, o->img);
	return 0;
}
static void
layout_rw(const char *d, const struct vec *fl, int kp, struct vec *ll, int wr,
          int so)
{
	char p[PM], ln[2048], k[128];
	FILE *f;
	size_t i, kl;
	const char *tb;
	JP(p, d, "layout.tsv");
	if (wr) {
		I(so, SV(ll)), DIE(!(f = fopen(p, "w")), "open %s:", p);
		fputs("# name\tpoints@scale\treference x y w h\t"
		      "placed x y w h\tsource\n",
		      f);
		for (i = 0; i < ll->n; i++)
			fprintf(f, "%s\n", ll->v[i]);
		DIE(ferror(f) || fclose(f), "write %s", p);
		return;
	}
	if (memset(ll, 0, sizeof(*ll)), !(f = fopen(p, "r")))
		return;
	while (fgets(ln, sizeof(ln), f)) {
		CT((mak4_chomp(ln), !*ln || *ln == '#'));
		tb = strchr(ln, '\t'),
		kl = tb ? (size_t)(tb - ln) : strlen(ln);
		kl = kl < 128 ? kl : 127, memcpy(k, ln, kl), k[kl] = 0;
		I((VH(fl, k) != 0) == kp, vpush(ll, ln));
	}
	fclose(f);
}
static void
load_prof(const char *pa, struct prof *o)
{
	FILE *f;
	char ln[1024], dg[128], ex[16];
	size_t cap = 0, len, i;
	int w, h, s, x, y, bw, bh;
	memset(o, 0, sizeof(*o));
	DIE(!pa || !*pa || !(f = fopen(pa, "r")), "open profile");
	while (fgets(ln, sizeof(ln), f)) {
		DIE((len = strlen(ln)) && ln[len - 1] != '\n' && !feof(f),
		    "bad");
		CT((mak4_chomp(ln), !*ln || *ln == '#'));
		DIE(sscanf(ln, "%d%d%d%d%d%d%d%127s%15s", &w, &h, &s, &x, &y,
		           &bw, &bh, dg, ex) != 8 ||
		            w <= 0 || h <= 0 || w > 4096 || h > 4096 ||
		            (s != 1 && s != 2) || x < 0 || y < 0 || bw <= 0 ||
		            bh <= 0 || bw > w * s - x || bh > h * s - y ||
		            strlen(dg) != 64,
		    "bad profile");
		for (i = 0; i < o->n; i++)
			DIE(o->v[i].w == w && o->v[i].h == h && o->v[i].s == s,
			    "duplicate profile");
		GR(o->v, o->n, cap);
		o->v[o->n].w = w, o->v[o->n].h = h, o->v[o->n].s = s;
		o->v[o->n++].r = CGR(x, y, bw, bh);
	}
	fclose(f), DIE(!o->n, "empty profile");
}
static CGRect
prof_b(const Hdr *h, const struct prof *p)
{
	size_t i;
	for (i = 0; i < p->n; i++)
		if (p->v[i].w == (int)h->width &&
		    p->v[i].h == (int)h->height && p->v[i].s == (int)h->scale)
			return p->v[i].r;
	die("no profile for %dx%d@%u", (int)h->width, (int)h->height,
	    h->scale);
}
static void
write_plan(const char *out, const struct fit *in, const struct vec *nms,
           struct recs *ls, struct vec *ll, const char *pp)
{
	static const char *const ex[6] = { ".png",  ".tif", ".tiff",
	                                   ".webp", ".jpg", ".jpeg" };
	struct vec es = { 0 }, fls = { 0 };
	struct {
		CGImageRef img;
		CGRect bd;
	} *all;
	struct prof pf = { 0 };
	size_t i, j, pln = 0, rl, sk = 0, sw, sh, bi, li;
	int mt = EQ(in->mode, "match"), sm = EQ(in->mode, "small");
	int lg = EQ(in->mode, "large"), app = sm || lg;
	char ab[PM], ra[PM], fp[PM], ft[PM * 2], sum[65];
	const char *rt = getenv("MAK4_ROOT"), *simg = ab, *dt, *nm, *bs;
	unsigned char *px;
	Bytes og, nx;
	Hdr h;
	CGRect rf, pl;
	double bk, lk, rw, rh, k;
	I(sm, load_prof(pp, &pf));
	if (!app && mak4_dir_exists(in->img)) {
		DIE(mak4_list_entries(in->img, &es, 0) < 0, "no images");
		for (i = 0; i < es.n; i++) {
			CT(!(dt = strrchr(es.v[i], '.')) || dt == es.v[i]);
			for (j = 0; j < 6 && strcasecmp(dt, ex[j]); j++)
				;
			I(j < 6 && (JP(fp, in->img, es.v[i]),
			            mak4_file_exists(fp)),
			  vpush(&fls, fp));
		}
		vfree(&es);
	} else
		vpush(&fls, in->img);
	DIE(!fls.n, "no images: %s", in->img);
	all = ecalloc(fls.n, sizeof(*all));
	for (i = 0; i < fls.n; i++)
		DIE(!(all[i].img = mak4_image_load(fls.v[i])), "decode"),
			I(!lg, (DIE(!(px = mak4_image_pixels_limit(
					      all[i].img, &sw, &sh, 8192)),
			            "measure"),
			        all[i].bd = AB(px, (int)sw, (int)sh,
			                       sm ? 255 : 128),
			        free(px), DIE(CGE(all[i].bd), "no artwork")));
	for (i = 0; i < nms->n; i++) {
		nm = nms->v[i], bi = fls.n, li = 0, bk = lk = 0;
		DIE(!valid_nm(nm), "bad cache name");
		CT((JP(fp, STORE, nm), !ST(fp)));
		RD0(fp, &og), SHA(og.data, og.len, sum);
		if (app) {
			nx = sm ? (DIE(!IBR(og.data, og.len, &h),
			               "bad header"),
			           rf = prof_b(&h, &pf),
			           repaint(&og, all[0].img, &rf, &all[0].bd, 0,
			                   1, 0)) :
			          repaint(&og, all[0].img, 0, 0, 0, 0, 0);
			BF(&og), recs_put(ls, nm, sum, nx.data, nx.len);
			continue;
		}
		mt ? (void)cache_px(&og, &h, &rf, 128) :
		     (DIE(!IBR(og.data, og.len, &h), "bad header"),
		      (void)(rf = CGR(0, 0, h.width * h.scale,
		                      h.height * h.scale)));
		DIE(CGE(rf), "empty cache bitmap");
		for (j = 0; j < fls.n; j++) {
			rw = mt ? RW(all[j].bd) :
			          (double)CGImageGetWidth(all[j].img);
			rh = mt ? RH(all[j].bd) :
			          (double)CGImageGetHeight(all[j].img);
			k = fmin(RW(rf) / rw, RH(rf) / rh);
			I(!j || k < lk, (li = j, lk = k));
			I(k <= 1. && (bi == fls.n || k > bk),
			  (bi = j, bk = k));
		}
		j = bi < fls.n ? bi : li;
		nx = repaint(&og, all[j].img, &rf, mt ? &all[j].bd : 0, 1, 0,
		             &pl);
		BF(&og), recs_put(ls, nm, sum, nx.data, nx.len), pln++;
		bs = strrchr(fls.v[j], '/');
		vpushf(ll, "%s\t%g@%u\t%g %g %g %g\t%g %g %g %g\t%s", nm,
		       (double)h.width, h.scale, R4(rf), R4(pl),
		       bs ? bs + 1 : fls.v[j]);
	}
	for (i = 0; i < fls.n; i++)
		CGImageRelease(all[i].img);
	free(all), vfree(&fls), save_bak(out, ls);
	if (app) {
		WT("app.txt", "%s\n", in->tgt),
			WT("size.txt", "%s\n", in->mode);
		DIE(sm && (JP(fp, out, "reference-profile.tsv"),
		           mak4_copy_file(pp, fp, 0644) < 0),
		    "copy %s:", pp);
		printf("Prepared %zu cache images for %s (%s)\nBackup: %s\n",
		       ls->n, in->tgt, in->mode, out),
			free(pf.v);
		return;
	}
	layout_rw(out, 0, 0, ll, 1, 1), NP(in->img, ab);
	I(rt && *rt, (NP(rt, ra), rl = strlen(ra),
	              sk = EQ(ra, "/")                           ? 1 :
	                   !strncmp(ab, ra, rl) && ab[rl] == '/' ? rl + 1 :
	                                                           0,
	              I(sk && ab[sk], simg = ab + sk)));
	WT("fit.txt", "%s\n%s\n%s\n", in->mode, simg, in->tgt);
	printf("Prepared %zu cache images for %s (%zu in backup, %s)\n"
	       "Backup: %s\n",
	       pln, in->tgt, ls->n, in->mode, out);
}
static int
edit_bak(const char *d, const struct vec *drop, int warm, struct cidx *x)
{
	struct fit in;
	struct recs rs = { 0 }, ls = { 0 };
	struct vec kp = { 0 }, st = { 0 }, ex = { 0 }, nms = { 0 };
	struct vec tn = { 0 }, ll = { 0 };
	char p[PM], rp[PM], now[65], rs2[65];
	Bytes rep;
	FILE *f;
	size_t i, k;
	int upd = 0;
	I(!drop, read_fit(d, &in, 1)), read_recs(d, &rs, 0, 0);
	for (i = 0; i < rs.n; i++) {
		const struct rec *r = &rs.v[i];
		JP(p, STORE, r->nm);
		if (drop && VH(drop, r->nm)) {
			I(ST(p), (fsha(p, now, 0, 0),
			          DIE(EQ(now, r->aft), "restore first")));
			continue;
		}
		if (!drop) {
			ST(p) ? fsha(p, now, 0, 0) : SN(now, "%s", r->aft);
			if (!EQ(now, r->bef) && !EQ(now, r->aft)) {
				VA(&st, r->nm);
				continue;
			}
		}
		DIE(RP(rp, d, r->nm), "path too long"), RD0(rp, &rep);
		I(!drop,
		  (SHA(rep.data, rep.len, rs2),
		   DIE(!EQ(rs2, r->aft), "checksum mismatch: %s", r->nm)));
		recs_put(&ls, r->nm, r->bef, rep.data, rep.len);
		I(!drop, VA(&kp, r->nm));
	}
	layout_rw(d, drop ? drop : &kp, !drop, &ll, 0, 0);
	if (drop) {
		for (i = 0; i < drop->n; i++)
			for (k = 0; k < 4; k++)
				I(SN(p, "%s/%s/%s%s", d,
				     k < 2 ? "original" : "replacement",
				     drop->v[i], k & 1 ? ".gz" : "") < PM,
				  unlink(p));
		save_bak(d, &ls), layout_rw(d, 0, 0, &ll, 1, 0);
		JP(p, d, "exclude.txt"), DIE(!(f = fopen(p, "a")), "open");
		for (i = 0; i < drop->n; i++)
			fprintf(f, "%s\n", drop->v[i]);
		DIE(ferror(f) || fclose(f), "write %s", p);
	} else {
		read_excl(d, &ex), target_names(in.tgt, warm ? 2 : 0, x, &tn);
		for (i = 0; i < tn.n; i++)
			I(!VH(&kp, tn.v[i]) && !VH(&ex, tn.v[i]),
			  VA(&nms, tn.v[i]));
		add_v(&nms, &st);
		!nms.n ? (void)printf("No new variants of %s (%zu covered).\n",
		                      in.tgt, kp.n) :
			 (SV(&nms), write_plan(d, &in, &nms, &ls, &ll, 0),
			  (void)(upd = 1));
	}
	recs_free(&rs), recs_free(&ls), vfree(&kp), vfree(&st);
	return vfree(&ex), vfree(&nms), vfree(&tn), vfree(&ll), upd;
}
static void
calc_mom(const unsigned char *px, int w, int h, double m[3])
{
	int x, y;
	double a;
	for (m[0] = m[1] = m[2] = 0, y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			a = px[((size_t)y * (size_t)w + x) * 4 + 3], m[0] += a,
			m[1] += a * (x + .5), m[2] += a * (y + .5);
	I(m[0] > 0, (m[1] /= m[0], m[2] /= m[0]));
}
static void
verify_size(const char *d, int md)
{
	struct {
		char nm[44], src[256];
		CGRect r, ap;
	} *pl = 0;
	struct {
		char nm[256];
		CGRect bd;
		double m[3];
	} *cs = 0;
	struct prof pf = { 0 };
	struct fit in = { 0 };
	struct recs rs = { 0 };
	size_t np = 0, pc = 0, nc = 0, cc = 0, i, gd = 0, vg = 0, pi, ci, sw,
	       sh;
	char p[PM], sp[PM], ln[2048], nm[64], sz[64], src[256], *sm;
	double v[8], l, t, rr, bb, k, off, ms, m[3];
	int w, ht, ok;
	Bytes nw;
	Hdr h;
	unsigned char *px, *spx;
	CGImageRef cg;
	CGRect a, pr, b;
	FILE *f;
	md == 2 ? (JP(p, d, "size.txt"), sm = mak4_read_line(p, 1),
	           DIE(!sm || !EQ(sm, "small"), "need small mode"), free(sm),
	           JP(p, d, "reference-profile.tsv"), load_prof(p, &pf)) :
		  (read_fit(d, &in, 1),
		   DIE(!EQ(in.mode, "match"), "need match"));
	I(md != 1, (icon_check(d, 0, 0, &vg, 0, 0, 0),
	            printf("Verified %zu cache files.\n", vg)));
	if (md != 2 && (JP(p, d, "layout.tsv"), (f = fopen(p, "r")))) {
		while (fgets(ln, sizeof(ln), f)) {
			CT((mak4_chomp(ln),
			    !*ln || *ln == '#' ||
			            sscanf(ln,
			                   "%63s%63s%lf%lf%lf%lf%lf%lf%lf%lf%"
			                   "255s",
			                   nm, sz, v, v + 1, v + 2, v + 3,
			                   v + 4, v + 5, v + 6, v + 7,
			                   src) != 11));
			GR(pl, np, pc), SN(pl[np].nm, "%s", nm);
			SN(pl[np].src, "%s", src);
			pl[np].r = CGR(v[4], v[5], v[6], v[7]);
			pl[np++].ap = CGR(v[0], v[1], v[2], v[3]);
		}
		fclose(f);
	}
	for (read_recs(d, &rs, 0, 0), i = 0; i < rs.n; i++) {
		const struct rec *r = &rs.v[i];
		md == 1 ? DIE(RP(p, d, r->nm), "path too long") :
			  JP(p, STORE, r->nm);
		RD0(p, &nw);
		if (md == 2) {
			cache_px(&nw, &h, &b, 255), BF(&nw);
			DIE(CGE(b), "no opaque body: %s", r->nm);
			a = prof_b(&h, &pf), ok = CGRectEqualToRect(b, a),
			gd += (size_t)ok;
			printf("%dpt@%ux (%g,%g) %gx%g ref (%g,%g) %gx%g %s\n",
			       (int)h.width, h.scale, R4(b), R4(a),
			       ok ? "MATCH" : "MISMATCH");
			continue;
		}
		px = cache_px(&nw, &h, 0, 0), BF(&nw);
		w = (int)(h.width * h.scale), ht = (int)(h.height * h.scale);
		for (pi = 0; pi < np && !EQ(pl[pi].nm, r->nm); pi++)
			;
		DIE(pi == np, "no layout: %s", r->nm);
		a = pl[pi].ap, pr = pl[pi].r, DIE(CGE(a), "no body");
		l = RX(pr) - RX(a), t = RY(pr) - RY(a);
		rr = CGRectGetMaxX(a) - CGRectGetMaxX(pr);
		bb = CGRectGetMaxY(a) - CGRectGetMaxY(pr);
		for (ci = 0; ci < nc && !EQ(cs[ci].nm, pl[pi].src); ci++)
			;
		if (ci == nc) {
			mak4_dir_exists(in.img) ? JP(sp, in.img, pl[pi].src) :
						  (void)SN(sp, "%s", in.img);
			DIE(!(cg = mak4_image_load(sp)), "decode %s", sp);
			DIE(!(spx = mak4_image_pixels_limit(cg, &sw, &sh,
			                                    8192)),
			    "measure %s", sp);
			CGImageRelease(cg), GR(cs, nc, cc), ci = nc++;
			SN(cs[ci].nm, "%s", pl[pi].src);
			cs[ci].bd = AB(spx, (int)sw, (int)sh, 128);
			DIE(CGE(cs[ci].bd), "no artwork: %s", sp);
			calc_mom(spx, (int)sw, (int)sh, cs[ci].m), free(spx);
		}
		k = RW(pr) / RW(cs[ci].bd), calc_mom(px, w, ht, m);
		off = hypot(
			m[1] - (RX(pr) + (cs[ci].m[1] - RX(cs[ci].bd)) * k),
			m[2] - (RY(pr) + (cs[ci].m[2] - RY(cs[ci].bd)) * k));
		ms = m[0] / (cs[ci].m[0] * k * k);
		ok = (fabs(RW(pr) - RW(a)) < .01 ||
		      fabs(RH(pr) - RH(a)) < .01) &&
		     l >= -.5 && t >= -.5 && rr >= -.5 && bb >= -.5 &&
		     fabs(l - rr) <= 1. && fabs(t - bb) <= 1. && off <= .5 &&
		     fabs(ms - 1.) <= .05;
		b = AB(px, w, ht, 128), free(px), gd += (size_t)ok;
		printf("%dpt@%ux %.8s: ref (%g,%g) %gx%g plan (%g,%g) %gx%g "
		       "got (%g,%g) %gx%g off %g mass x%g %s\n",
		       (int)h.width, h.scale, r->nm, R4(a), R4(pr), R4(b), off,
		       ms, ok ? "OK" : "FAIL");
	}
	DIE(gd != rs.n, "size audit failed (%zu/%zu)", gd, rs.n);
	printf("PASS: %zu bitmaps verified.\n", gd);
	free(pf.v), free(cs), free(pl), recs_free(&rs);
}
static int
batch_step(int i, struct bctx *b, char *e, size_t c)
{
	char d[PM], p[PM], q[PM], sum[65], xt[64];
	struct recs rs = { 0 };
	struct vec cr = { 0 };
	struct stat own, st;
	Bytes by = { 0 };
	Hdr h;
	const struct rec *r;
	const char *nm;
	size_t k, cnt = 0;
	int sp, fd, sfd = -1, pr, es, fr, ok;
	if (b->kind == 3) {
		char eb[ESZ];
		return icon_check(b->av[i + 2], 0, &b->live[i], 0, &b->st[i],
		                  eb, sizeof(eb));
	}
	NP(b->av[i + 2], d);
	if (b->kind == 2)
		return icon_check(d, b->flag, 0, &b->cnt[i], 0, e, c);
	I(b->kind == 1, b->cnt[i] = 0);
	RET(b->kind == 1 && geteuid() != 0, "root required");
	if (read_recs(d, &rs, e, c) < 0)
		return -1;
	if (!b->kind) {
		JP(q, d, ".compressed"), sp = ST(q);
		for (k = 0; k < rs.n; k++) {
			r = &rs.v[k];
			FG(RP(p, d, r->nm), ef, "path too long");
			if (ST(p) && XTAG(p, r->aft)) {
				GT(!sp && comp_hfs(p, e, c) < 0, ef);
				continue;
			}
			GT(RD(p, &by, e, c) < 0, ef);
			SHA(by.data, by.len, sum);
			FG(!EQ(sum, r->aft), ef, "checksum: %s", r->nm);
			GT(mak4_icon_write(p, by.data, by.len, e, c) < 0, ef);
			BF(&by);
		}
		I((fd = open(q, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
		             0644)) >= 0,
		  close(fd));
		return recs_free(&rs), 0;
	}
	FG((sfd = open(STORE, O_DIRECTORY | O_CLOEXEC)) < 0 ||
	           fstat(sfd, &own),
	   ef, "open store");
	for (k = 0; k < rs.n; k++) {
		r = &rs.v[k], nm = r->nm, *sum = 0, es = 0;
		CT(EQ(r->bef, r->aft));
		pthread_mutex_lock(&clk),
			I((fr = !VH(&clm, nm)), vpush(&clm, nm));
		pthread_mutex_unlock(&clk);
		CT(!fr);
		JP(q, STORE, nm), pr = !fstatat(sfd, nm, &st, NF);
		FG(!pr && errno != ENOENT, ef, "stat %s: %s", nm,
		   strerror(errno));
		FG(pr && (!S_ISREG(st.st_mode) || st.st_nlink != 1), ef,
		   "bad %s", nm);
		GT(pr && (es = entry_st(d, r, q, &st, sum, e, c)) < 0, ef);
		if (b->flag) {
			CT(es <= 0);
			FG(unlinkat(sfd, nm, 0) && errno != ENOENT, ef,
			   "unlink %s", nm);
			cnt++;
			continue;
		}
		CT(es == 2);
		FG(pr && !es && !EQ(sum, r->bef), ef, "changed: %s", nm);
		FG(pr && unlinkat(sfd, nm, 0), ef, "unlink %s", nm);
		FG(RP(p, d, nm), ef, "path too long");
		if (clonefileat(AT_FDCWD, p, sfd, nm, CLONE_NOFOLLOW)) {
			GT(RD(p, &by, e, c) < 0, ef);
			SHA(by.data, by.len, sum);
			FG(!EQ(sum, r->aft) || !IBR(by.data, by.len, &h), ef,
			   "bad backup: %s", nm);
			FG((fd = openat(sfd, nm,
			                O_WRONLY | O_CREAT | O_EXCL |
			                        O_NOFOLLOW | O_CLOEXEC,
			                0644)) < 0,
			   ef, "open %s", nm);
			vpush(&cr, nm),
				ok = !mak4_write_all(fd, by.data, by.len);
			close(fd), BF(&by);
			FG(!ok, ef, "write %s", nm);
		} else
			vpush(&cr, nm);
		FG(fchownat(sfd, nm, own.st_uid, own.st_gid, NF) ||
		           fchmodat(sfd, nm, 0644, NF),
		   ef, "chmod %s", nm);
		cnt++;
	}
	return vfree(&cr), close(sfd), recs_free(&rs), b->cnt[i] = cnt, 0;
ef:
	for (k = 0; sfd >= 0 && k < cr.n; k++)
		unlinkat(sfd, cr.v[k], 0);
	return BF(&by), vfree(&cr), recs_free(&rs), I(sfd >= 0, close(sfd)),
	       -1;
}
static void
par_w(void *raw, size_t x)
{
	struct bctx *b = raw;
	char *eb = b->errs + x * ESZ;
	I(batch_step((int)x, b, eb, ESZ) < 0 && !*eb, errf(eb, ESZ, "failed"));
}
static void
run_batch(struct bctx *b, int n, int par)
{
	int i;
	char e[ESZ] = "";
	if (n <= 0)
		return;
	if (!par) {
		for (i = 0; i < n; i++)
			DIE(batch_step(i, b, e, ESZ) < 0, "%s", e);
		return;
	}
	b->errs = ecalloc((size_t)n, ESZ);
	dispatch_apply_f((size_t)n, dispatch_get_global_queue(25, 0), b,
	                 par_w);
	for (i = 0; i < n; i++)
		DIE(b->errs[i * ESZ], "%s", b->errs + i * ESZ);
	free(b->errs);
}
int
mak4_icon_main(int argc, char **argv, int is_app)
{
	struct {
		char *t, dig[256];
	} *dg = 0;
	void *pl;
	const char *cmd = argc > 1 ? argv[1] : "", *sz, **sts;
	char p[PM], p2[PM], out[PM], *end = 0, *ln;
	struct vec nms = { 0 }, ll = { 0 }, *lv;
	struct recs ls = { 0 };
	struct fit in = { 0 };
	struct bctx bc = { argv, 0, 0, 0, 0, 0, 0 };
	struct cidx idx;
	struct stat sb;
	Bytes b;
	Hdr h;
	CGRect r;
	size_t i, rm = 0, nd = 0, dc = 0;
	int st = 0, k, n, as, dfd, ok, fr;
	long rsz = 256;
	id ic, im;
	CGImageRef cg;
	pl = objc_autoreleasePoolPush();
	if (EQ(cmd, "update") && argc == 3)
		NP(argv[2], p), st = edit_bak(p, 0, 1, 0) ? 0 : 3;
	else if (argc >= 3 && (EQ(cmd, "expand") || EQ(cmd, "apply") ||
	                       EQ(cmd, "restore") || EQ(cmd, "verify") ||
	                       EQ(cmd, "verify-restored"))) {
		n = argc - 2,
		bc.kind = (*cmd == 'v') * 2 + (*cmd != 'e' && *cmd != 'v');
		bc.flag = EQ(cmd, "restore") || EQ(cmd, "verify-restored");
		bc.cnt = bc.kind ? ecalloc((size_t)n, sizeof(size_t)) : 0;
		for (run_batch(&bc, n, !is_app), k = 0; bc.kind && k < n; k++)
			printf(bc.kind == 1 ? "%s %zu cache bitmaps.\n" :
			                      "%s %zu cache files.\n",
			       bc.kind == 2 ? "Verified" :
			       bc.flag      ? "Removed" :
			                      "Replaced",
			       bc.cnt[k]);
		free(bc.cnt);
	} else if ((EQ(cmd, "verify-size") || EQ(cmd, "check-size")) &&
	           argc == 3)
		NP(argv[2], p), JP(p2, p, "fit.txt"),
			verify_size(p, is_app && *cmd == 'v' && !ST(p2) ?
			                       2 :
			                       *cmd == 'c');
	else if (EQ(cmd, "prepare") && (is_app ? (argc >= 5 && argc <= 7) :
	                                         (argc >= 4 && argc <= 6))) {
		sz = argc >= 6 ? argv[5] : "large";
		as = is_app && !(argc == 6 && EQ(sz, "match"));
		if (is_app) {
			app_path(argv[2], 1, p, PM);
			NP(argv[3], in.img), NP(argv[4], out);
			SN(in.mode, "%s", as ? sz : "match");
			SN(in.tgt, as ? "%s" : "app:%s", p);
		} else {
			SN(in.mode, "%s", argc >= 5 ? argv[4] : "match");
			NP(argv[2], in.img), NP(argv[3], out);
			SN(in.tgt, "%s", argc == 6 ? argv[5] : "folder");
		}
		DIE(as ? (!EQ(sz, "small") && !EQ(sz, "large")) :
		         (!EQ(in.mode, "match") && !EQ(in.mode, "canvas")),
		    "invalid fit/size mode");
		DIE(ST(out), "backup exists: %s", out);
		target_names(as ? (SN(p2, "app:%s", p), p2) : in.tgt,
		             as ? 1 : 2, 0, &nms);
		DIE(!nms.n, "no icon cache entries for %s", in.tgt);
		write_plan(out, &in, &nms, &ls, &ll, argc == 7 ? argv[6] : "");
		recs_free(&ls), vfree(&ll);
	} else if ((is_app && (EQ(cmd, "reset-list") || EQ(cmd, "inspect")) &&
	            argc == 3) ||
	           (!is_app && EQ(cmd, "inspect") && argc <= 3)) {
		target_names(is_app ? (SN(p, "app:%s", argv[2]), p) :
		                      (argc == 3 ? argv[2] : "folder"),
		             is_app ? 0 : 2, 0, &nms);
		for (i = 0; i < nms.n; i++) {
			CT(is_app &&
			   printf("%s%s%s\n", *cmd == 'i' ? STORE : "",
			          *cmd == 'i' ? "/" : "", nms.v[i]));
			JP(p, STORE, nms.v[i]), printf("%s", p);
			I(ST(p),
			  (RD0(p, &b), cache_px(&b, &h, &r, 128), BF(&b),
			   printf("\t%dpt@%ux\tbody %g,%g %gx%g", (int)h.width,
			          h.scale, R4(r))));
			putchar('\n');
		}
	} else if (is_app && EQ(cmd, "reset-delete") && argc >= 3) {
		for (k = 2; k < argc; k++)
			VA(&nms, argv[k]);
		DIE(geteuid() != 0, "root required"),
			DIE(!nms.n, "no entries");
		DIE((dfd = open(STORE, O_DIRECTORY | O_CLOEXEC)) < 0,
		    "open store");
		for (i = 0; i < nms.n; i++) {
			DIE(!valid_nm(nms.v[i]), "bad name: %s", nms.v[i]);
			fr = fstatat(dfd, nms.v[i], &sb, NF);
			CT(fr && errno == ENOENT);
			DIE(fr || !S_ISREG(sb.st_mode) ||
			            (unlinkat(dfd, nms.v[i], 0) &&
			             errno != ENOENT),
			    "unlink %s", nms.v[i]),
				rm++;
		}
		close(dfd), printf("Deleted %zu cache bitmaps.\n", rm);
	} else if (EQ(cmd, "render") &&
	           (is_app ? argc == 4 : (argc >= 3 && argc <= 5))) {
		I(!is_app && argc >= 4,
		  (errno = 0, rsz = strtol(argv[3], &end, 10),
		   DIE(!*argv[3] || !end || *end || errno == ERANGE ||
		               rsz <= 0 || rsz > INT_MAX,
		       "bad size")));
		is_app ? (SN(p, "app:%s", argv[2]), NP(argv[3], out)) :
			 (NP(argv[2], out),
			  (void)SN(p, "%s", argc == 5 ? argv[4] : "folder"));
		ic = target_icon(p, 1), SUP(ic, SGEN);
		im = gen_img(ic, (int)rsz, 1., 0, 0, 0, 0);
		DIE(!(cg = im ? MSG(CGImageRef, im, "CGImage") : 0), "render");
		ok = !mak4_image_write_png(cg, out), MV(ic, "release");
		DIE(!ok, "PNG failed"), printf("Rendered: %s\n", out);
	} else if (!is_app && EQ(cmd, "forget") && argc >= 4) {
		for (NP(argv[2], p), k = 3; k < argc; k++)
			VA(&nms, argv[k]);
		edit_bak(p, &nms, 0, 0);
	} else if (!is_app && EQ(cmd, "update-cached") && argc >= 3) {
		for (idx_rw(&idx, 0), k = 2; k < argc; k++)
			NP(argv[k], p), ok = edit_bak(p, 0, 0, &idx),
					printf("%s\t%s\n", ok ? "new" : "same",
					       argv[k]);
		idx_rw(&idx, 1);
	} else if (!is_app && EQ(cmd, "status") && argc >= 3) {
		n = argc - 2, idx_rw(&idx, 0),
		lv = ecalloc((size_t)n, sizeof(*lv));
		sts = ecalloc((size_t)n, sizeof(*sts));
		bc.kind = 3, bc.live = lv, bc.st = sts;
		for (k = 2; k < argc; k++) {
			void *ipl = objc_autoreleasePoolPush();
			*out = 0, JP(p, argv[k], "fit.txt"),
			JP(p2, argv[k], "app.txt");
			ST(p)  ? I(!read_fit(argv[k], &in, 0),
			           SN(out, "%s", in.tgt)) :
			ST(p2) ? (I((ln = mak4_read_line(p2, 1)) && *ln,
			            SN(out, "app:%s", ln)),
			          free(ln)) :
				 (void)0;
			if (*out) {
				for (i = 0; i < nd && !EQ(dg[i].t, out); i++)
					;
				I(i == nd,
				  (ic = target_icon(out, 0), GR(dg, nd, dc),
				   dg[nd].t = copy_string(out),
				   SN(dg[nd++].dig, "%s",
				      ic ? DTXT(MID(ic, "digest")) : ""),
				   I(ic, MV(ic, "release"))));
				add_v(&lv[k - 2], idx_get(&idx, dg[i].dig, 0));
			}
			objc_autoreleasePoolPop(ipl);
		}
		for (i = 0; i < nd; i++)
			free(dg[i].t);
		free(dg), dg = 0, nd = 0, idx_rw(&idx, 1);
		for (run_batch(&bc, n, 1), k = 2; k < argc; k++)
			printf("%s\t%s\n", sts[k - 2], argv[k]);
		for (k = 0; k < n; k++)
			vfree(&lv[k]);
		free(lv), free(sts);
	} else
		die("usage: %s prepare|update|expand|apply|restore|verify|"
		    "verify-restored|verify-size|check-size|render|inspect "
		    "...",
		    argv0);
	return vfree(&nms), objc_autoreleasePoolPop(pl), st;
}
