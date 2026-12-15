#define _DARWIN_C_SOURCE
#include <CommonCrypto/CommonDigest.h>
#include <ImageIO/ImageIO.h>
#include <dirent.h>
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
#include <sys/clonefile.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>
#include "digest.h"
#include "icon-bitmap.h"
#include "util.h"
#include "icon-cache.h"
#include "image.h"
#include "objc.h"
#define has_xtag mkd_icon_has_xattr
#define valid_nm mkd_icon_valid_name
#define EQ(a, b) (!strcmp((a), (b)))
#define SN(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define RP(o, d, n) \
        ((unsigned)SN((o), "%s/replacement/%s", (d), (n)) >= PATH_MAX)
#define RX(r) (r).origin.x
#define RY(r) (r).origin.y
#define RW(r) (r).size.width
#define RH(r) (r).size.height
#define R4(r) RX(r), RY(r), RW(r), RH(r)
#define I(c, x) ((c) ? (void)(x) : (void)0)
#define OEXCL (O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC)
#define DTXT(o) ((o) ? mkd_utf8(MID((o), "description")) : "")
#define DIE(x, ...) I((x), die(__VA_ARGS__))
#define GR(p, n, c)                                                   \
        ((p) = (n) < (c) ? (p) :                                      \
                           erealloc((p), ((c) = (c) ? (c) * 2 : 32) * \
                                                 sizeof(*(p))))
#define RV(c, v) \
        if (c)   \
        return (v)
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
typedef struct mkd_icon_bytes Bytes;
typedef struct mkd_icon_bitmap Hdr;
struct rec {
	char nm[44], bef[65], aft[65];
	Bytes rep;
};
struct recs {
	struct rec *v;
	size_t n, cap;
};
struct fit {
	char mode[32], img[PATH_MAX], tgt[PATH_MAX];
};
struct cidx {
	struct {
		char *dig;
		struct vec nms;
	} *v;
	size_t *ht;
	size_t n, cap, hcap;
};
struct bctx {
	char **av, *errs;
	size_t *cnt;
};
static pthread_mutex_t clk = PTHREAD_MUTEX_INITIALIZER;
static struct vec clm;
static int fw_loaded[2];
static int errf(char *, size_t, const char *, ...)
	__attribute__((format(printf, 3, 4)));
static int
errf(char *e, size_t c, const char *f, ...)
{
	char b[MKD_ICON_ERRSZ];
	va_list ap;
	va_start(ap, f);
	vsnprintf(e && c ? e : b, e && c ? c : MKD_ICON_ERRSZ, f, ap);
	return va_end(ap), e ? -1 : (die("%s", b), -1);
}
static void
load_fw(int ak)
{
	I(!fw_loaded[ak],
	  (DIE(!dlopen(ak ? "/System/Library/Frameworks/AppKit.framework/"
	                    "AppKit" :
	                    "/System/Library/PrivateFrameworks/"
	                    "IconServices.framework/IconServices",
	               RTLD_LAZY) &&
	               !ak,
	       "load IconServices failed"),
	   fw_loaded[ak] = 1));
}
static id
icls(const char *n)
{
	id c = (load_fw(0), CLS(n));
	DIE(!c, "missing class: %s", n);
	return c;
}
static void
add_v(struct vec *d, const struct vec *s)
{
	size_t i;
	for (i = 0; s && i < s->n; i++)
		mkd_vec_add_unique(d, s->v[i]);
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
	for (; l > 1 && d[l - 1] == '/'; l--)
		;
	DIE((unsigned)snprintf(o, c, "%.*s/%s",
	                       (int)(l == 1 && *d == '/' ? 0 : l), d, r) >= c,
	    "path too long");
}
static void
norm_path(const char *p, char *o, size_t c)
{
	char j[PATH_MAX * 2], cwd[PATH_MAX];
	size_t of[512], dp = 0, pos = 0, l;
	const char *s = p, *e;
	if (!p || *p != '/')
		DIE(!getcwd(cwd, PATH_MAX), "getcwd:"),
			s = !p || !*p ? cwd : (jpath(j, sizeof(j), cwd, p), j);
	for (; *(s += strspn(s, "/")); s += l) {
		e = strchr(s, '/'), l = e ? (size_t)(e - s) : strlen(s);
		if (l == 2 && s[0] == '.' && s[1] == '.')
			I(dp, pos = of[--dp]);
		else if (l != 1 || *s != '.') {
			DIE(dp >= 512 || pos + 1 + l >= c, "path too long");
			of[dp++] = pos;
			o[pos++] = '/';
			memcpy(o + pos, s, l);
			pos += l;
		}
	}
	DIE(!pos && c < 2, "path too long");
	I(!pos, o[pos++] = '/');
	o[pos] = 0;
}
void
mkd_icon_bytes_free(Bytes *b)
{
	free(b->data);
	b->data = 0;
	b->len = 0;
}
int
mkd_icon_read(const char *p, Bytes *o, char *e, size_t c)
{
	int fd;
	size_t pos = 0, sz;
	ssize_t n;
	struct stat st;
	unsigned char *buf;
	o->data = 0;
	o->len = 0;
	RET((fd = open(p, O_RDONLY | O_CLOEXEC)) < 0, "open %s", p);
	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
	    (uint64_t)st.st_size > (32u << 20)) {
		close(fd);
		return errf(e, c, "bad size: %s", p);
	}
	for (sz = (size_t)st.st_size, buf = emalloc(sz ? sz : 1); pos < sz;) {
		CT((n = read(fd, buf + pos, sz - pos)) < 0 && errno == EINTR);
		if (n <= 0) {
			free(buf);
			close(fd);
			return errf(e, c, "read %s", p);
		}
		pos += (size_t)n;
	}
	close(fd);
	o->data = buf;
	o->len = sz;
	return 0;
}
int
mkd_icon_write(const char *p, const unsigned char *d, size_t n, char *e,
                size_t c)
{
	char t[PATH_MAX], sum[65];
	int fd, ok;
	RET((unsigned)SN(t, "%s.XXXXXX", p) >= PATH_MAX, "path too long");
	RET((fd = mkstemp(t)) < 0, "mkstemp %s", p);
	mkd_sha256_bytes(d, n, sum);
	ok = !mkd_write_all(fd, d, n) && !fchmod(fd, 0644) &&
	     !fsetxattr(fd, MKD_ICON_XATTR, sum, 64, 0, 0);
	ok = !close(fd) && ok;
	if (!ok || rename(t, p)) {
		unlink(t);
		return errf(e, c, "finish %s", p);
	}
	return 0;
}
static int
cache_bounds_err(const Bytes *b, Hdr *ho, CGRect *bo, int ma, char *e,
                 size_t c)
{
	Hdr h = { 0 };
	size_t w, ht, n;
	unsigned char *px;
	RET(!mkd_icon_bitmap_read(b->data, b->len, &h), "bad cache header");
	if (ho)
		*ho = h;
	w = h.width * h.scale;
	ht = h.height * h.scale;
	n = w * ht * 4;
	px = emalloc(n);
	if (!mkd_icon_bitmap_rgba8(b->data, b->len, px, n)) {
		free(px);
		return errf(e, c, "bad pixels");
	}
	*bo = mkd_image_alpha_bounds(px, (int)w, (int)ht, ma);
	free(px);
	return 0;
}
static unsigned char *
cache_px(const Bytes *b, Hdr *ho, CGRect *bo, int ma)
{
	Hdr h = { 0 };
	size_t w, ht, n;
	unsigned char *px;
	if (bo) {
		cache_bounds_err(b, ho, bo, ma, NULL, 0);
		return NULL;
	}
	DIE(!mkd_icon_bitmap_read(b->data, b->len, &h), "bad cache header");
	I(ho, *ho = h);
	w = h.width * h.scale;
	ht = h.height * h.scale;
	n = w * ht * 4;
	px = emalloc(n);
	DIE(!mkd_icon_bitmap_rgba8(b->data, b->len, px, n), "bad pixels");
	return px;
}
static Bytes
repaint(const Bytes *old, CGImageRef img, const CGRect *tgt, const CGRect *bd,
        int rnd, CGRect *pl)
{
	Hdr h = { 0 };
	Bytes o;
	int w, ht;
	CGColorSpaceRef cs;
	CGContextRef cx;
	double iw = CGImageGetWidth(img), ih = CGImageGetHeight(img), k, px,
	       py;
	CGRect s = bd ? *bd : CGRectMake(0, 0, iw, ih), d;
	DIE(!mkd_icon_bitmap_read(old->data, old->len, &h),
	    "bad cache header");
	o = (Bytes){ ecalloc(old->len, 1), old->len },
	w = (int)(h.width * h.scale), ht = (int)(h.height * h.scale),
	d = tgt ? *tgt : CGRectMake(0, 0, w, ht),
	k = fmin(RW(d) / RW(s), RH(d) / RH(s)),
	px = RX(d) + (RW(d) - RW(s) * k) / 2.,
	py = RY(d) + (RH(d) - RH(s) * k) / 2.;
	I(rnd, (px = round(px), py = round(py)));
	I(pl, *pl = CGRectMake(px, py, RW(s) * k, RH(s) * k));
	memcpy(o.data, old->data, h.offset);
	if (h.format != MKD_ICON_RGBA16F)
		cx = mkd_bitmap_ctx((size_t)w, (size_t)ht, 0,
		                     o.data + h.offset);
	else {
		cs = CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
		cx = CGBitmapContextCreate(o.data + h.offset, (size_t)w,
		                           (size_t)ht, 16, (size_t)w * 8, cs,
		                           0x1101u);
		I(cs, CGColorSpaceRelease(cs));
	}
	DIE(!cx, "bitmap context");
	CGContextSetInterpolationQuality(cx, kCGInterpolationHigh);
	CGContextDrawImage(cx,
	                   CGRectMake(px - RX(s) * k,
	                              ht - py - (ih - RY(s)) * k, iw * k,
	                              ih * k),
	                   img);
	CGContextRelease(cx);
	return o;
}
static uint64_t
cidx_hash(const char *s)
{
	uint64_t h = 14695981039346656037ULL;
	for (; *s; s++) {
		h ^= (unsigned char)*s;
		h *= 1099511628211ULL;
	}
	return h;
}
static void
cidx_rehash(struct cidx *x, size_t ncap)
{
	size_t *nh = ecalloc(ncap, sizeof(*nh));
	size_t i, mask = ncap - 1;
	for (i = 0; i < x->n; i++) {
		size_t slot = (size_t)cidx_hash(x->v[i].dig) & mask;
		while (nh[slot])
			slot = (slot + 1) & mask;
		nh[slot] = i + 1;
	}
	free(x->ht);
	x->ht = nh;
	x->hcap = ncap;
}
static struct vec *
idx_get(struct cidx *x, const char *dig, int add)
{
	size_t mask, slot, idx;
	if (!dig || !*dig)
		return 0;
	if (x->hcap) {
		mask = x->hcap - 1;
		slot = (size_t)cidx_hash(dig) & mask;
		while ((idx = x->ht[slot])) {
			if (EQ(x->v[idx - 1].dig, dig))
				return &x->v[idx - 1].nms;
			slot = (slot + 1) & mask;
		}
	}
	if (!add)
		return 0;
	if (x->n * 2 >= x->hcap)
		cidx_rehash(x, x->hcap ? x->hcap * 2 : 256);
	GR(x->v, x->n, x->cap);
	x->v[x->n].dig = copy_string(dig);
	memset(&x->v[x->n].nms, 0, sizeof(x->v[0].nms));
	mask = x->hcap - 1;
	slot = (size_t)cidx_hash(dig) & mask;
	while (x->ht[slot])
		slot = (slot + 1) & mask;
	x->ht[slot] = x->n + 1;
	return &x->v[x->n++].nms;
}
static void
idx_rw(struct cidx *o, int fr)
{
	const char *p, *nl, *ld, *bm;
	char dig[256] = "", ln[1024];
	size_t i, l;
	void *pl;
	if (fr) {
		for (i = 0; i < o->n; i++) {
			free(o->v[i].dig);
			vfree(&o->v[i].nms);
		}
		free(o->v);
		free(o->ht);
		memset(o, 0, sizeof(*o));
		return;
	}
	memset(o, 0, sizeof(*o));
	pl = objc_autoreleasePoolPush();
	p = DTXT(MID(icls("ISIconCache"), "defaultIconCache"));
	while (*p) {
		nl = strchr(p, '\n'), l = nl ? (size_t)(nl - p) : strlen(p),
		l -= l && p[l - 1] == '\r', l = l < 1024 ? l : 1023,
		memcpy(ln, p, l), ln[l] = 0, p = nl ? nl + 1 : p + strlen(p);
		if (mkd_starts(ln, "Item ["))
			*dig = 0;
		else if ((ld = ln + strspn(ln, " \t")),
		         mkd_starts(ld, "UUID: "))
			SN(dig, "%s", ld + 6);
		else
			I(*dig && (bm = strstr(ln, "Bitmap filename: ")),
			  mkd_vec_add_unique(idx_get(o, dig, 1), bm + 17));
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
recs_free(struct recs *rs)
{
	size_t i;
	for (i = 0; i < rs->n; i++)
		mkd_icon_bytes_free(&rs->v[i].rep);
	free(rs->v);
	memset(rs, 0, sizeof(*rs));
}
static void
recs_put(struct recs *l, const char *nm, const char *bef, unsigned char *d,
         size_t n)
{
	struct rec *r;
	DIE(strlen(nm) >= 44 || strlen(bef) != 64, "bad stage entry");
	GR(l->v, l->n, l->cap),
		r = &l->v[l->n++], SN(r->nm, "%s", nm), SN(r->bef, "%s", bef),
		mkd_sha256_bytes(d, n, r->aft), r->rep = (Bytes){ d, n };
}
static int
read_recs(const char *d, struct recs *o, char *e, size_t c)
{
	char p[PATH_MAX], nm[128], bef[128], aft[128];
	struct rec *r;
	FILE *f;
	int rc;
	memset(o, 0, sizeof(*o));
	jpath(p, sizeof(p), d, "manifest.tsv");
	RET(!(f = fopen(p, "r")), "missing manifest.tsv");
	while ((rc = fscanf(f, "%127s", nm)) != EOF) {
		FG(rc != 1 || fscanf(f, "%127s%127s", bef, aft) != 2 ||
		           !valid_nm(nm) || strlen(bef) != 64 ||
		           strlen(aft) != 64 || o->n >= 999,
		   fail, "invalid manifest");
		GR(o->v, o->n, o->cap);
		r = &o->v[o->n++];
		memset(r, 0, sizeof(*r));
		memcpy(r->nm, nm, 44);
		memcpy(r->bef, bef, 65);
		memcpy(r->aft, aft, 65);
	}
	FG(ferror(f), fail, "read manifest");
	fclose(f);
	return 0;
fail:
	return fclose(f), recs_free(o), -1;
}
static int
save_stage(const char *out, struct recs *l, char *e, size_t c)
{
	char rd[PATH_MAX], p[PATH_MAX];
	FILE *f;
	size_t i;
	RET(!l->n, "no cache entries");
	if (l->n > 1)
		qsort(l->v, l->n, sizeof(*l->v), rcmp);
	jpath(rd, sizeof(rd), out, "replacement");
	mkdir_p(rd);
	chmod(out, 0700);
	for (i = 0; i < l->n; i++) {
		jpath(p, sizeof(p), rd, l->v[i].nm);
		if (mkd_icon_write(p, l->v[i].rep.data, l->v[i].rep.len, e,
		                   c) != 0)
			return -1;
	}
	jpath(p, sizeof(p), out, "manifest.tsv");
	RET(!(f = fopen(p, "w")), "open %s:", p);
	for (i = 0; i < l->n; i++)
		fprintf(f, "%s\t%s\t%s\n", l->v[i].nm, l->v[i].bef,
		        l->v[i].aft);
	RET(ferror(f) || fclose(f), "write %s", p);
	return 0;
}
static int
app_path(const char *arg, int req, char *o, size_t c, char *e, size_t esz)
{
	char cd[PATH_MAX], pl[PATH_MAX], rs[PATH_MAX];
	const char *p = arg;
	size_t n;
	id f;
	*o = 0;
	if (!mkd_stat_is(arg, 0)) {
		if (!*arg || *arg == '/' ||
		    (load_fw(1),
		     !(f = MSG1(id, mkd_ws(),
		                "URLForApplicationWithBundleIdentifier:", id,
		                STR(arg)))))
			return req ? errf(e, esz, "app not found: %s", arg) :
			             0;
		SN(cd, "%s", DTXT(MID(f, "path")));
		p = cd;
	}
	if (!mkd_stat_is(p, 0))
		return 0;
	if (!realpath(p, rs) || (n = strlen(rs)) >= c)
		return req ? errf(e, esz, "resolve %s", p) : 0;
	memcpy(o, rs, n + 1);
	jpath(pl, sizeof(pl), o, "Contents/Info.plist");
	if (n < 4 || !EQ(o + n - 4, ".app") || !mkd_stat_is(pl, 0)) {
		*o = 0;
		return req ? errf(e, esz, "not a .app: %s", p) : 0;
	}
	return 0;
}
static const char *
norm_tgt(const char *t, int is_app, char *buf, size_t cap)
{
	if (!is_app || EQ(t, "folder") || mkd_starts(t, "type:") ||
	    mkd_starts(t, "app:") || mkd_ends(t, ".app", 0) || *t == '/')
		return t;
	DIE((unsigned)snprintf(buf, cap, "app:%s", t) >= cap, "path too long");
	return buf;
}
static id
target_icon(const char *t, int st, char *e, size_t esz)
{
	id ic = nil, pr;
	char a[PATH_MAX], b[256], *td;
	if (EQ(t, "folder")) {
		ic = MSG1(id, MID(icls("ISIcon"), "alloc"),
		          "initWithType:", id, STR("public.folder"));
		if (st) {
			char sub[PATH_MAX];
			if (!ic || !mkd_responds(ic, "digest")) {
				if (ic)
					MV(ic, "release");
				errf(e, esz, "missing API: %s", "digest");
				return nil;
			}
			td = mkd_mktemp(0, "foldericon-probe", 1);
			if (!td) {
				MV(ic, "release");
				errf(e, esz, "mkdtemp:");
				return nil;
			}
			/* Probe a dot-free child dir: a ".XXXXXX" basename
			 * makes IconServices return ISTagIcon instead of
			 * ISTypeIcon(public.folder). */
			jpath(sub, sizeof(sub), td, "probe");
			if (mkdir(sub, 0700) != 0) {
				rmdir(td);
				free(td);
				MV(ic, "release");
				errf(e, esz, "mkdir:");
				return nil;
			}
			pr = MSG1(id, MID(icls("ISIcon"), "alloc"),
			          "initWithURL:", id,
			          MSG1(id, icls("NSURL"),
			               "fileURLWithPath:", id, STR(sub)));
			SN(b, "%s", pr ? DTXT(MID(pr, "digest")) : "");
			rmdir(sub);
			rmdir(td);
			free(td);
			SN(a, "%s", DTXT(MID(ic, "digest")));
			if (pr)
				MV(pr, "release");
			if (!*a || !EQ(a, b)) {
				MV(ic, "release");
				errf(e, esz, "folder mismatch");
				return nil;
			}
		}
	} else if (mkd_starts(t, "type:")) {
		ic = MSG1(id, MID(icls("ISIcon"), "alloc"),
		          "initWithType:", id, STR(t + 5));
	} else if (mkd_starts(t, "app:") || mkd_ends(t, ".app", 0)) {
		if (app_path(mkd_starts(t, "app:") ? t + 4 : t, st, a,
		             PATH_MAX, e, esz) != 0 ||
		    !*a)
			return nil;
		ic = MSG1(id, MID(icls("ISIcon"), "alloc"), "initWithURL:", id,
		          MSG1(id, icls("NSURL"), "fileURLWithPath:", id,
		               STR(a)));
	} else {
		if (!mkd_stat_is(t, 0)) {
			if (st)
				errf(e, esz, "not found: %s", t);
			return nil;
		}
		ic = MSG1(id, MID(icls("ISIcon"), "alloc"), "initWithURL:", id,
		          MSG1(id, icls("NSURL"), "fileURLWithPath:", id,
		               STR(t)));
		if (ic && st &&
		    EQ(object_getClassName(ic), "ISGenericFolderIcon")) {
			MV(ic, "release");
			errf(e, esz, "%s generic folder", t);
			return nil;
		}
	}
	if (!ic || !mkd_responds(ic, "digest")) {
		if (ic)
			MV(ic, "release");
		if (st)
			errf(e, esz, "missing API: %s", "digest");
		return nil;
	}
	return ic;
}
static int
target_names(const char *t, int w, struct cidx *shared_idx, struct vec *o,
             char *e, size_t esz)
{
	static const int szs[10] = {
		16, 18, 24, 32, 48, 64, 96, 128, 256, 512
	};
	id ic, ca, d, im, u, tk;
	struct cidx local_idx;
	struct cidx *idx = shared_idx;
	size_t k, nb = (size_t)(w ? w : 1);
	char nm[64];
	void *pl;
	memset(o, 0, sizeof(*o));
	ic = target_icon(t, 1, e, esz);
	if (!ic)
		return -1;
	ca = MID(icls("ISIconCache"), "defaultIconCache");
	if (!mkd_responds(ic, SGEN)) {
		MV(ic, "release");
		return errf(e, esz, "missing API: %s", SGEN);
	}
	if (!ca || !mkd_responds(ca, SFIND)) {
		MV(ic, "release");
		return errf(e, esz, "missing API: %s", SFIND);
	}
	for (k = 0; w > 0 && k < nb * 120; k++) {
		pl = objc_autoreleasePoolPush();
		d = u = tk = nil;
		im = gen_img(ic, szs[(k / 2) % 10], (k & 1) ? 2. : 1.,
		             (int)((k / 40) % 3), (int)((k / 20) % 2),
		             (long)(k / 120), &d);
		if (!im || MB(im, "placeholder")) {
			if (d)
				MV(d, "release");
			objc_autoreleasePoolPop(pl);
			MV(ic, "release");
			vfree(o);
			return errf(e, esz, "placeholder icon refused");
		}
		if (MSG4(BOOL, ca, SFIND, id, ic, id, d, id *, &u, id *,
		         &tk) &&
		    u) {
			SN(nm, "%s.isdata", DTXT(u));
			mkd_vec_add_unique(o, nm);
		}
		MV(d, "release");
		objc_autoreleasePoolPop(pl);
	}
	if (!idx) {
		idx_rw(&local_idx, 0);
		idx = &local_idx;
	}
	add_v(o, idx_get(idx, DTXT(MID(ic, "digest")), 0));
	if (!shared_idx)
		idx_rw(&local_idx, 1);
	if (o->n > 1)
		qsort(o->v, o->n, sizeof(*o->v), mkd_name_cmp);
	MV(ic, "release");
	return 0;
}
static int
layout_rw(const char *d, const struct vec *fl, int kp, struct vec *ll, int wr,
          int so, char *e, size_t c)
{
	char p[PATH_MAX], ln[2048], k[128];
	FILE *f;
	size_t i, kl;
	const char *tb;
	jpath(p, sizeof(p), d, "layout.tsv");
	if (wr) {
		if (so && ll->n > 1)
			qsort(ll->v, ll->n, sizeof(*ll->v), mkd_name_cmp);
		RET(!(f = fopen(p, "w")), "open %s:", p);
		fputs("# name\tpoints@scale\treference x y w h\t"
		      "placed x y w h\tsource\n",
		      f);
		for (i = 0; i < ll->n; i++)
			fprintf(f, "%s\n", ll->v[i]);
		RET(ferror(f) || fclose(f), "write %s", p);
		return 0;
	}
	memset(ll, 0, sizeof(*ll));
	if (!(f = fopen(p, "r")))
		return 0;
	while (fgets(ln, sizeof(ln), f)) {
		mkd_chomp(ln);
		if (!*ln || *ln == '#')
			continue;
		tb = strchr(ln, '\t');
		kl = tb ? (size_t)(tb - ln) : strlen(ln);
		if (kl >= sizeof(k))
			kl = sizeof(k) - 1;
		memcpy(k, ln, kl);
		k[kl] = 0;
		if ((mkd_vec_has(fl, k) != 0) == kp)
			vpush(ll, ln);
	}
	fclose(f);
	return 0;
}
static int
write_plan(const char *out, const struct fit *in, const struct vec *nms,
           struct recs *ls, struct vec *ll, int verbose, char *e, size_t c)
{
	struct vec es = { 0 }, fls = { 0 };
	struct {
		CGImageRef img;
		CGRect bd;
	} *all = NULL;
	size_t i, j, pln = 0, sw, sh, bi, li, loaded = 0;
	int mt = EQ(in->mode, "match"), lg = EQ(in->mode, "large"), rc = -1;
	char fp[PATH_MAX], sum[65];
	const char *st_dir = mkd_icon_store(), *dt, *nm;
	unsigned char *px;
	Bytes og = { 0 }, nx;
	Hdr h;
	CGRect rf, pl;
	double bk, lk, k;
	if (!lg && mkd_dir_exists(in->img)) {
		static const char *const ex[6] = { ".png",  ".tif", ".tiff",
		                                   ".webp", ".jpg", ".jpeg" };
		if (mkd_list_entries(in->img, &es, 0) < 0)
			return errf(e, c, "no images");
		for (i = 0; i < es.n; i++) {
			dt = strrchr(es.v[i], '.');
			if (!dt || dt == es.v[i])
				continue;
			for (j = 0; j < 6 && !mkd_ends(dt, ex[j], 1); j++)
				;
			if (j < 6) {
				jpath(fp, sizeof(fp), in->img, es.v[i]);
				if (mkd_file_exists(fp))
					vpush(&fls, fp);
			}
		}
		vfree(&es);
	} else {
		vpush(&fls, in->img);
	}
	FG(!fls.n, out_err, "no images: %s", in->img);
	all = ecalloc(fls.n, sizeof(*all));
	for (i = 0; i < fls.n; i++) {
		all[i].img = mkd_image_load(fls.v[i]);
		FG(!all[i].img, out_err, "decode");
		loaded = i + 1;
		if (mt) {
			px = mkd_image_pixels_limit(all[i].img, &sw, &sh,
			                            8192);
			FG(!px, out_err, "measure");
			all[i].bd = mkd_image_alpha_bounds(px, (int)sw,
			                                   (int)sh, 128);
			free(px);
			FG(CGRectIsEmpty(all[i].bd), out_err, "no artwork");
		} else {
			all[i].bd =
				CGRectMake(0, 0, CGImageGetWidth(all[i].img),
				           CGImageGetHeight(all[i].img));
		}
	}
	for (i = 0; i < nms->n; i++) {
		nm = nms->v[i];
		bi = fls.n;
		li = 0;
		bk = lk = 0;
		FG(!valid_nm(nm), out_err, "bad cache name");
		jpath(fp, sizeof(fp), st_dir, nm);
		if (!mkd_stat_is(fp, 0))
			continue;
		if (mkd_icon_read(fp, &og, e, c) != 0)
			goto out_err;
		mkd_sha256_bytes(og.data, og.len, sum);
		if (lg) {
			nx = repaint(&og, all[0].img, 0, 0, 0, 0);
			mkd_icon_bytes_free(&og);
			recs_put(ls, nm, sum, nx.data, nx.len);
			continue;
		}
		if (mt) {
			if (cache_bounds_err(&og, &h, &rf, 128, e, c) != 0)
				goto out_err;
		} else {
			FG(!mkd_icon_bitmap_read(og.data, og.len, &h), out_err,
			   "bad header");
			rf = CGRectMake(0, 0, h.width * h.scale,
			                h.height * h.scale);
		}
		FG(CGRectIsEmpty(rf), out_err, "empty cache bitmap");
		for (j = 0; j < fls.n; j++) {
			k = fmin(RW(rf) / RW(all[j].bd),
			         RH(rf) / RH(all[j].bd));
			if (!j || k < lk) {
				li = j;
				lk = k;
			}
			if (k <= 1. && (bi == fls.n || k > bk)) {
				bi = j;
				bk = k;
			}
		}
		j = bi < fls.n ? bi : li;
		nx = repaint(&og, all[j].img, &rf, mt ? &all[j].bd : 0, 1,
		             &pl);
		mkd_icon_bytes_free(&og);
		recs_put(ls, nm, sum, nx.data, nx.len);
		pln++;
		vpushf(ll, "%s\t%g@%u\t%g %g %g %g\t%g %g %g %g\t%s", nm,
		       (double)h.width, h.scale, R4(rf), R4(pl), fls.v[j]);
	}
	if (save_stage(out, ls, e, c) != 0)
		goto out_err;
	if (!lg) {
		if (layout_rw(out, 0, 0, ll, 1, 1, e, c) != 0)
			goto out_err;
		if (verbose)
			printf("Prepared %zu cache images for %s (%s)\n", pln,
			       in->tgt, in->mode);
	} else if (verbose) {
		printf("Prepared %zu cache images for %s (%s)\n", ls->n,
		       in->tgt, in->mode);
	}
	rc = 0;
out_err:
	mkd_icon_bytes_free(&og);
	for (i = 0; i < loaded; i++)
		CGImageRelease(all[i].img);
	free(all);
	vfree(&fls);
	return rc;
}
static int
prepare_one(int is_app, const char *tgt_arg, const char *img_arg,
            const char *out_arg, const char *mode_arg, struct cidx *shared_idx,
            int batch, char *e, size_t esz)
{
	char p[PATH_MAX], p2[PATH_MAX], out[PATH_MAX];
	struct fit in = { 0 };
	struct vec nms = { 0 }, ll = { 0 };
	struct recs ls = { 0 };
	int as = is_app && !EQ(mode_arg, "match");
	int rc = -1;

	norm_path(img_arg, in.img, sizeof(in.img));
	norm_path(out_arg, out, sizeof(out));
	if (is_app) {
		if (app_path(tgt_arg, 1, p, PATH_MAX, e, esz) != 0)
			return -1;
		SN(in.mode, "%s", as ? mode_arg : "match");
		SN(in.tgt, as ? "%s" : "app:%s", p);
	} else {
		SN(in.mode, "%s", mode_arg);
		SN(in.tgt, "%s", tgt_arg);
	}
	if (as ? !EQ(mode_arg, "large") :
	         (!EQ(in.mode, "match") && !EQ(in.mode, "canvas")))
		return errf(e, esz, "invalid fit/size mode");
	if (mkd_stat_is(out, 0))
		return errf(e, esz, "stage dir exists: %s", out);
	if (as)
		SN(p2, "app:%s", p);
	if (target_names(as ? p2 : in.tgt, as ? 1 : 2, shared_idx, &nms, e,
	                 esz) != 0)
		goto done;
	if (!nms.n) {
		errf(e, esz, "no icon cache entries for %s", in.tgt);
		goto done;
	}
	rc = write_plan(out, &in, &nms, &ls, &ll, !batch, e, esz);
done:
	recs_free(&ls);
	vfree(&ll);
	vfree(&nms);
	return rc;
}
static void
forget_stage(const char *d, const struct vec *drop)
{
	struct recs rs = { 0 };
	struct vec ll = { 0 };
	char p[PATH_MAX];
	FILE *f;
	size_t i;
	int has_ly;
	read_recs(d, &rs, 0, 0);
	for (i = 0; i < drop->n; i++)
		I(!RP(p, d, drop->v[i]), unlink(p));
	jpath(p, sizeof(p), d, "layout.tsv");
	has_ly = mkd_stat_is(p, 0);
	I(has_ly, (layout_rw(d, drop, 0, &ll, 0, 0, NULL, 0),
	           layout_rw(d, 0, 0, &ll, 1, 0, NULL, 0), vfree(&ll)));
	jpath(p, sizeof(p), d, "manifest.tsv");
	DIE(!(f = fopen(p, "w")), "open %s:", p);
	for (i = 0; i < rs.n; i++)
		I(!mkd_vec_has(drop, rs.v[i].nm),
		  fprintf(f, "%s\t%s\t%s\n", rs.v[i].nm, rs.v[i].bef,
		          rs.v[i].aft));
	DIE(ferror(f) || fclose(f), "write %s", p);
	recs_free(&rs);
}
static void
calc_mom(const unsigned char *px, int w, int h, double m[3])
{
	int x, y;
	double a;
	for (m[0] = m[1] = m[2] = 0, y = 0; y < h; y++)
		for (x = 0; x < w; x++) {
			a = px[((size_t)y * (size_t)w + x) * 4 + 3];
			m[0] += a;
			m[1] += a * (x + .5);
			m[2] += a * (y + .5);
		}
	I(m[0] > 0, (m[1] /= m[0], m[2] /= m[0]));
}
static void
check_size(const char *d)
{
	struct {
		char nm[44], src[PATH_MAX];
		CGRect r, ap;
	} *pl = 0;
	struct {
		char nm[PATH_MAX];
		CGRect bd;
		double m[3];
	} *cs = 0;
	struct recs rs = { 0 };
	size_t np = 0, pc = 0, nc = 0, cc = 0, i, gd = 0, pi, ci, sw, sh;
	char p[PATH_MAX], ln[PATH_MAX * 2], *f1, *f2, *f3, *f4;
	double v[8], l, t, rr, bb, k, off, ms, m[3];
	int w, ht, ok;
	Bytes nw;
	Hdr h;
	unsigned char *px, *spx;
	CGImageRef cg;
	CGRect a, pr, b;
	FILE *f;
	jpath(p, sizeof(p), d, "layout.tsv");
	DIE(!(f = fopen(p, "r")), "missing layout");
	while (fgets(ln, sizeof(ln), f)) {
		mkd_chomp(ln);
		CT(!*ln || *ln == '#');
		f1 = strchr(ln, '\t'), f2 = f1 ? strchr(f1 + 1, '\t') : 0,
		f3 = f2 ? strchr(f2 + 1, '\t') : 0,
		f4 = f3 ? strchr(f3 + 1, '\t') : 0;
		CT(!f4 || (size_t)(f1 - ln) >= 44 ||
		   strlen(f4 + 1) >= PATH_MAX ||
		   sscanf(f2 + 1, "%lf%lf%lf%lf", v, v + 1, v + 2, v + 3) !=
		           4 ||
		   sscanf(f3 + 1, "%lf%lf%lf%lf", v + 4, v + 5, v + 6,
		          v + 7) != 4);
		GR(pl, np, pc);
		snprintf(pl[np].nm, sizeof(pl[np].nm), "%.*s", (int)(f1 - ln),
		         ln);
		SN(pl[np].src, "%s", f4 + 1);
		pl[np].r = CGRectMake(v[4], v[5], v[6], v[7]);
		pl[np++].ap = CGRectMake(v[0], v[1], v[2], v[3]);
	}
	fclose(f);
	for (read_recs(d, &rs, 0, 0), i = 0; i < rs.n; i++) {
		const struct rec *r = &rs.v[i];
		DIE(RP(p, d, r->nm), "path too long");
		mkd_icon_read(p, (&nw), 0, 0);
		px = cache_px(&nw, &h, 0, 0);
		mkd_icon_bytes_free(&nw);
		w = (int)(h.width * h.scale);
		ht = (int)(h.height * h.scale);
		for (pi = 0; pi < np && !EQ(pl[pi].nm, r->nm); pi++)
			;
		DIE(pi == np, "no layout: %s", r->nm);
		a = pl[pi].ap;
		pr = pl[pi].r;
		DIE(CGRectIsEmpty(a), "no body");
		l = RX(pr) - RX(a);
		t = RY(pr) - RY(a);
		rr = CGRectGetMaxX(a) - CGRectGetMaxX(pr);
		bb = CGRectGetMaxY(a) - CGRectGetMaxY(pr);
		for (ci = 0; ci < nc && !EQ(cs[ci].nm, pl[pi].src); ci++)
			;
		I(ci == nc,
		  (DIE(!(cg = mkd_image_load(pl[pi].src)), "decode %s",
		       pl[pi].src),
		   DIE(!(spx = mkd_image_pixels_limit(cg, &sw, &sh, 8192)),
		       "measure %s", pl[pi].src),
		   CGImageRelease(cg), GR(cs, nc, cc), ci = nc++,
		   SN(cs[ci].nm, "%s", pl[pi].src),
		   cs[ci].bd =
		           mkd_image_alpha_bounds(spx, (int)sw, (int)sh, 128),
		   DIE(CGRectIsEmpty(cs[ci].bd), "no artwork: %s", pl[pi].src),
		   calc_mom(spx, (int)sw, (int)sh, cs[ci].m), free(spx)));
		k = RW(pr) / RW(cs[ci].bd);
		calc_mom(px, w, ht, m);
		off = hypot(
			m[1] - (RX(pr) + (cs[ci].m[1] - RX(cs[ci].bd)) * k),
			m[2] - (RY(pr) + (cs[ci].m[2] - RY(cs[ci].bd)) * k));
		ms = m[0] / (cs[ci].m[0] * k * k);
		ok = (fabs(RW(pr) - RW(a)) < .01 ||
		      fabs(RH(pr) - RH(a)) < .01) &&
		     l >= -.5 && t >= -.5 && rr >= -.5 && bb >= -.5 &&
		     fabs(l - rr) <= 1. && fabs(t - bb) <= 1. && off <= .5 &&
		     fabs(ms - 1.) <= .05;
		b = mkd_image_alpha_bounds(px, w, ht, 128);
		free(px);
		gd += (size_t)ok;
		printf("%dpt@%ux %.8s: ref (%g,%g) %gx%g plan (%g,%g) %gx%g "
		       "got (%g,%g) %gx%g off %g mass x%g %s\n",
		       (int)h.width, h.scale, r->nm, R4(a), R4(pr), R4(b), off,
		       ms, ok ? "OK" : "FAIL");
	}
	DIE(gd != rs.n, "size audit failed (%zu/%zu)", gd, rs.n);
	printf("PASS: %zu bitmaps verified.\n", gd);
	free(cs);
	free(pl);
	recs_free(&rs);
}
static int
batch_apply(int i, struct bctx *b, char *e, size_t c)
{
	const char *st_dir = (mkd_icon_store()), *nm;
	char d[PATH_MAX], p[PATH_MAX], q[PATH_MAX], tmpnm[64], sum[65];
	struct recs rs = { 0 };
	struct stat own, st;
	Bytes by = { 0 };
	Hdr h;
	const struct rec *r;
	size_t k, cnt = 0;
	int fd, sfd = -1, pr, fr, ok, has_tmp = 0;
	b->cnt[i] = 0;
	RET(EQ(st_dir, MKD_ICON_STORE_DEFAULT) && geteuid() != 0,
	    "root required");
	norm_path(b->av[i + 2], d, sizeof(d));
	RV(read_recs(d, &rs, e, c) < 0, -1);
	FG((sfd = open(st_dir, O_DIRECTORY | O_CLOEXEC)) < 0 ||
	           fstat(sfd, &own),
	   ef, "open store");
	for (k = 0; k < rs.n; k++) {
		r = &rs.v[k];
		nm = r->nm;
		pthread_mutex_lock(&clk);
		I((fr = !mkd_vec_has(&clm, nm)), vpush(&clm, nm));
		pthread_mutex_unlock(&clk);
		CT(!fr);
		pr = !fstatat(sfd, nm, &st, AT_SYMLINK_NOFOLLOW);
		FG(!pr && errno != ENOENT, ef, "stat %s: %s", nm,
		   strerror(errno));
		FG(pr && (!S_ISREG(st.st_mode) || st.st_nlink != 1), ef,
		   "bad %s", nm);
		FG(RP(p, d, nm), ef, "path too long");
		GT(mkd_icon_read(p, &by, e, c) < 0, ef);
		mkd_sha256_bytes(by.data, by.len, sum);
		FG(!EQ(sum, r->aft) ||
		           !mkd_icon_bitmap_read(by.data, by.len, &h),
		   ef, "bad staged file: %s", nm);
		SN(tmpnm, ".mkd-%d-%d-%zu.tmp", (int)getpid(), i, k);
		jpath(q, sizeof(q), st_dir, tmpnm);
		if (clonefileat(AT_FDCWD, p, sfd, tmpnm, CLONE_NOFOLLOW)) {
			FG((fd = openat(sfd, tmpnm, OEXCL, 0644)) < 0, ef,
			   "open %s", nm);
			has_tmp = 1;
			ok = !mkd_write_all(fd, by.data, by.len) &&
			     !fsetxattr(fd, MKD_ICON_XATTR, r->aft, 64, 0, 0);
			ok = !close(fd) && ok;
			mkd_icon_bytes_free(&by);
			FG(!ok, ef, "write %s", nm);
		} else {
			has_tmp = 1;
			FG(fstatat(sfd, tmpnm, &st, AT_SYMLINK_NOFOLLOW) ||
			           !S_ISREG(st.st_mode) ||
			           st.st_size != (off_t)by.len,
			   ef, "bad staged file: %s", nm);
			mkd_icon_bytes_free(&by);
			FG(!has_xtag(q, r->aft) &&
			           setxattr(q, MKD_ICON_XATTR, r->aft, 64, 0,
			                    XATTR_NOFOLLOW),
			   ef, "xattr %s", nm);
		}
		FG(fchownat(sfd, tmpnm, own.st_uid, own.st_gid,
		            AT_SYMLINK_NOFOLLOW) ||
		           fchmodat(sfd, tmpnm, 0644, AT_SYMLINK_NOFOLLOW),
		   ef, "chmod %s", nm);
		FG(renameat(sfd, tmpnm, sfd, nm), ef, "rename %s", nm);
		has_tmp = 0;
		cnt++;
	}
	close(sfd);
	recs_free(&rs);
	b->cnt[i] = cnt;
	return 0;
ef:
	I(sfd >= 0 && has_tmp, unlinkat(sfd, tmpnm, 0));
	mkd_icon_bytes_free(&by);
	recs_free(&rs);
	I(sfd >= 0, close(sfd));
	return -1;
}
static void
par_w(void *raw, size_t x)
{
	struct bctx *b = raw;
	char *eb = b->errs + x * MKD_ICON_ERRSZ;
	I(batch_apply((int)x, b, eb, MKD_ICON_ERRSZ) < 0 && !*eb,
	  errf(eb, MKD_ICON_ERRSZ, "failed"));
}
static void
run_batch(struct bctx *b, int n, int par)
{
	int i;
	char e[MKD_ICON_ERRSZ] = "";
	if (n <= 0)
		return;
	if (!par) {
		for (i = 0; i < n; i++)
			DIE(batch_apply(i, b, e, MKD_ICON_ERRSZ) < 0, "%s",
			    e);
		return;
	}
	b->errs = ecalloc((size_t)n, MKD_ICON_ERRSZ);
	dispatch_apply_f((size_t)n, dispatch_get_global_queue(25, 0), b,
	                 par_w);
	for (i = 0; i < n; i++)
		DIE(b->errs[i * MKD_ICON_ERRSZ], "%s",
		    b->errs + i * MKD_ICON_ERRSZ);
	free(b->errs);
}
static int
unlink_tagged_entry(int sfd, const char *dir_path, const char *nm, char *err,
                    size_t cap)
{
	struct stat sb;
	char p[PATH_MAX];
	size_t l;
	if (!valid_nm(nm))
		return errf(err, cap, "bad name: %s", nm ? nm : "");
	if (fstatat(sfd, nm, &sb, AT_SYMLINK_NOFOLLOW))
		return errno == ENOENT ? 0 :
		                         errf(err, cap, "stat %s: %s", nm,
		                              strerror(errno));
	if (!S_ISREG(sb.st_mode))
		return errf(err, cap, "not a regular file: %s", nm);
	l = strlen(dir_path);
	for (; l > 1 && dir_path[l - 1] == '/'; l--)
		;
	if ((unsigned)SN(p, "%.*s/%s",
	                 (int)(l == 1 && *dir_path == '/' ? 0 : l), dir_path,
	                 nm) >= PATH_MAX)
		return errf(err, cap, "path too long: %s", nm);
	if (!has_xtag(p, 0))
		return 0;
	if (unlinkat(sfd, nm, 0))
		return errno == ENOENT ? 0 : errf(err, cap, "unlink %s", nm);
	return 1;
}
static void
reset_themed(void)
{
	const char *st_dir = (mkd_icon_store());
	struct vec nms = { 0 };
	struct stat sb;
	struct dirent *de;
	DIR *dp;
	char p[PATH_MAX];
	size_t i, rm = 0;
	int dfd, fr;
	DIE(EQ(st_dir, MKD_ICON_STORE_DEFAULT) && geteuid() != 0,
	    "root required");
	if (!(dp = opendir(st_dir))) {
		DIE(errno != ENOENT, "open store");
		printf("Removed 0 cache bitmaps.\n");
		return;
	}
	dfd = dirfd(dp);
	while ((de = readdir(dp))) {
		CT(!valid_nm(de->d_name));
		CT(fstatat(dfd, de->d_name, &sb, AT_SYMLINK_NOFOLLOW) ||
		   !S_ISREG(sb.st_mode));
		jpath(p, sizeof(p), st_dir, de->d_name);
		I(has_xtag(p, 0), mkd_vec_add_unique(&nms, de->d_name));
	}
	closedir(dp);
	if (nms.n) {
		DIE((dfd = open(st_dir, O_DIRECTORY | O_CLOEXEC)) < 0,
		    "open store");
		for (i = 0; i < nms.n; i++) {
			fr = unlink_tagged_entry(dfd, st_dir, nms.v[i], 0, 0);
			rm += (size_t)(fr > 0);
		}
		close(dfd);
	}
	vfree(&nms);
	printf("Removed %zu cache bitmaps.\n", rm);
}
int
mkd_icon_main(int argc, char **argv, int is_app)
{
	struct {
		char *t, dig[256];
	} *dg = 0;
	void *pl = objc_autoreleasePoolPush();
	const char *cmd = argc > 1 ? argv[1] : "",
		   *st_dir = (mkd_icon_store()), *tg;
	char p[PATH_MAX], p2[PATH_MAX], out[PATH_MAX], *end = 0;
	struct vec nms = { 0 }, *lv;
	struct bctx bc = { argv, 0, 0 };
	struct cidx idx;
	struct stat sb;
	Bytes b;
	Hdr h;
	CGRect r;
	size_t i, j, rm = 0, nd = 0, dc = 0, tot, th;
	int k, n, dfd, ok, fr;
	long rsz = 256;
	id ic, im;
	CGImageRef cg;
	if (EQ(cmd, "apply") && argc >= 3) {
		n = argc - 2;
		bc.cnt = ecalloc((size_t)n, sizeof(size_t));
		for (run_batch(&bc, n, !is_app), k = 0; k < n; k++)
			printf("Replaced %zu cache bitmaps.\n", bc.cnt[k]);
		free(bc.cnt);
		vfree(&clm);
	} else if (EQ(cmd, "check-size") && argc == 3) {
		norm_path(argv[2], p, sizeof(p));
		check_size(p);
	} else if (EQ(cmd, "prepare") && argc >= 4 + is_app && argc <= 6) {
		const char *tgt_arg =
			is_app ? argv[2] : (argc == 6 ? argv[5] : "folder");
		const char *img_arg = argv[2 + is_app];
		const char *out_arg = argv[3 + is_app];
		const char *mode_arg =
			is_app ? (argc >= 6 ? argv[5] : "large") :
				 (argc >= 5 ? argv[4] : "match");
		prepare_one(is_app, tgt_arg, img_arg, out_arg, mode_arg, NULL,
		            0, NULL, 0);
	} else if (EQ(cmd, "prepare-batch") && argc >= 6 &&
	           ((argc - 2) % 4) == 0) {
		int count = (argc - 2) / 4;
		idx_rw(&idx, 0);
		for (k = 0; k < count; k++) {
			void *ipl = objc_autoreleasePoolPush();
			char err[MKD_ICON_ERRSZ] = "";
			const char *tgt_arg = argv[2 + k * 4];
			const char *img_arg = argv[2 + k * 4 + 1];
			const char *out_arg = argv[2 + k * 4 + 2];
			const char *mode_arg = argv[2 + k * 4 + 3];
			if (prepare_one(is_app, tgt_arg, img_arg, out_arg,
			                mode_arg, &idx, 1, err,
			                sizeof(err)) == 0) {
				printf("OK\t%d\n", k);
			} else {
				fprintf(stderr, "%s: %s: %s\n", argv0, tgt_arg,
				        err);
				printf("FAIL\t%d\n", k);
			}
			fflush(stdout);
			objc_autoreleasePoolPop(ipl);
		}
		idx_rw(&idx, 1);
	} else if (EQ(cmd, "inspect") && (is_app ? argc == 3 : argc <= 3))
		for (tg = is_app ? norm_tgt(argv[2], 1, p2, PATH_MAX) :
		                   (argc == 3 ? argv[2] : "folder"),
		    target_names(tg, is_app ? 0 : 2, NULL, &nms, NULL, 0),
		    i = 0;
		     i < nms.n; i++)
			is_app ? (void)printf("%s/%s\n", st_dir, nms.v[i]) :
				 (jpath(p, sizeof(p), st_dir, nms.v[i]),
				  printf("%s", p),
				  I(mkd_stat_is(p, 0),
				    (mkd_icon_read(p, (&b), 0, 0),
				     cache_px(&b, &h, &r, 128),
				     mkd_icon_bytes_free(&b),
				     printf("\t%dpt@%ux\tbody %g,%g %gx%g",
				            (int)h.width, h.scale, R4(r)))),
				  (void)putchar('\n'));
	else if (EQ(cmd, "reset-themed") && argc == 2)
		reset_themed();
	else if (EQ(cmd, "reset-list") && argc >= 3) {
		for (idx_rw(&idx, 0), k = 2; k < argc; k++) {
			void *ipl = objc_autoreleasePoolPush();
			tg = norm_tgt(argv[k], is_app, p, PATH_MAX);
			I((ic = target_icon(tg, 0, NULL, 0)),
			  (add_v(&nms,
			         idx_get(&idx, DTXT(MID(ic, "digest")), 0)),
			   MV(ic, "release")));
			objc_autoreleasePoolPop(ipl);
		}
		for (idx_rw(&idx, 1),
		     I((&nms)->n > 1, qsort((&nms)->v, (&nms)->n,
		                            sizeof(*(&nms)->v), mkd_name_cmp)),
		     i = 0;
		     i < nms.n; i++) {
			CT(!valid_nm(nms.v[i]));
			jpath(p2, sizeof(p2), st_dir, nms.v[i]);
			I(!lstat(p2, &sb) && S_ISREG(sb.st_mode) &&
			          has_xtag(p2, 0),
			  printf("%s\n", nms.v[i]));
		}
	} else if (EQ(cmd, "reset-delete") && argc >= 3) {
		for (k = 2; k < argc; k++)
			mkd_vec_add_unique(&nms, argv[k]);
		DIE(EQ(st_dir, MKD_ICON_STORE_DEFAULT) && geteuid() != 0,
		    "root required");
		DIE((dfd = open(st_dir, O_DIRECTORY | O_CLOEXEC)) < 0,
		    "open store");
		for (i = 0; i < nms.n; i++) {
			fr = unlink_tagged_entry(dfd, st_dir, nms.v[i], 0, 0);
			rm += (size_t)(fr > 0);
		}
		close(dfd);
		printf("Deleted %zu cache bitmaps.\n", rm);
	} else if (EQ(cmd, "render") &&
	           (is_app ? argc == 4 : argc >= 3 && argc <= 5))
		I(!is_app && argc >= 4,
		  (errno = 0, rsz = strtol(argv[3], &end, 10),
		   DIE(!*argv[3] || !end || *end || errno == ERANGE ||
		               rsz <= 0 || rsz > INT_MAX,
		       "bad size"))),
			is_app ? (SN(p, "app:%s", argv[2]),
			          norm_path(argv[3], out, sizeof(out))) :
				 (norm_path(argv[2], out, sizeof(out)),
				  (void)SN(p, "%s",
				           argc == 5 ? argv[4] : "folder")),
			ic = target_icon(p, 1, NULL, 0),
			DIE(!ic || !mkd_responds(ic, SGEN), "missing API: %s",
			    SGEN),
			im = gen_img(ic, (int)rsz, 1., 0, 0, 0, 0),
			DIE(!(cg = im ? MSG(CGImageRef, im, "CGImage") : 0),
			    "render"),
			ok = !mkd_image_write_png(cg, out), MV(ic, "release"),
			DIE(!ok, "PNG failed"), printf("Rendered: %s\n", out);
	else if (EQ(cmd, "forget") && argc >= 4) {
		for (norm_path(argv[2], p, sizeof(p)), k = 3; k < argc; k++)
			mkd_vec_add_unique(&nms, argv[k]);
		forget_stage(p, &nms);
	} else if (EQ(cmd, "status") && argc >= 3) {
		for (idx_rw(&idx, 0), k = 2; k < argc; k++) {
			void *ipl = objc_autoreleasePoolPush();
			tg = norm_tgt(argv[k], is_app, p, PATH_MAX);
			for (i = 0; i < nd && !EQ(dg[i].t, tg); i++)
				;
			if (i == nd) {
				ic = target_icon(tg, 0, NULL, 0);
				GR(dg, nd, dc);
				dg[nd].t = copy_string(tg);
				SN(dg[nd++].dig, "%s",
				   ic ? DTXT(MID(ic, "digest")) : "");
				I(ic, MV(ic, "release"));
			}
			lv = idx_get(&idx, dg[i].dig, 0);
			tot = th = 0;
			for (j = 0; lv && j < lv->n; j++) {
				jpath(p2, sizeof(p2), st_dir, lv->v[j]);
				if (!lstat(p2, &sb) && S_ISREG(sb.st_mode)) {
					tot++;
					th += (size_t)has_xtag(p2, 0);
				}
			}
			printf("%s\t%s\n",
			       tot && th == tot ? "applied" :
			       th               ? "partial" :
			                          "none",
			       argv[k]);
			objc_autoreleasePoolPop(ipl);
		}
		for (i = 0; i < nd; i++)
			free(dg[i].t);
		free(dg);
		idx_rw(&idx, 1);
	} else if (EQ(cmd, "any-themed") && argc == 2) {
		int found = 0;
		idx_rw(&idx, 0);
		for (i = 0; !found && i < idx.n; i++)
			for (j = 0; !found && j < idx.v[i].nms.n; j++) {
				jpath(p2, sizeof(p2), st_dir,
				      idx.v[i].nms.v[j]);
				if (has_xtag(p2, 0))
					found = 1;
			}
		idx_rw(&idx, 1);
		vfree(&nms);
		objc_autoreleasePoolPop(pl);
		return found ? 0 : 1;
	} else
		die("usage: %s prepare|prepare-batch|apply|forget|check-size|"
		    "status|reset-themed|reset-list|reset-delete|render|"
		    "inspect ...",
		    argv0);
	vfree(&nms);
	objc_autoreleasePoolPop(pl);
	return 0;
}
