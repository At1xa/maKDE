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

#define OEXCL (O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC)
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
static struct {
	char **slots;
	size_t n, cap;
} clm;
static int fw_loaded[2];

static int errf(char *, size_t, const char *, ...)
	__attribute__((format(printf, 3, 4)));

static const char *
desc_text(id obj)
{
	return obj ? mkd_utf8(MID(obj, "description")) : "";
}

static int
rep_path(char out[PATH_MAX], const char *dir, const char *name)
{
	return (unsigned)snprintf(out, PATH_MAX, "%s/replacement/%s", dir,
	                          name) >= PATH_MAX;
}

static int
errf(char *e, size_t c, const char *f, ...)
{
	char b[MKD_ICON_ERRSZ];
	va_list ap;

	va_start(ap, f);
	vsnprintf(e && c ? e : b, e && c ? c : MKD_ICON_ERRSZ, f, ap);
	va_end(ap);
	if (!e)
		die("%s", b);
	return -1;
}

static void
load_fw(int ak)
{
	const char *path;

	if (fw_loaded[ak])
		return;
	path = ak ? "/System/Library/Frameworks/AppKit.framework/AppKit" :
	            "/System/Library/PrivateFrameworks/IconServices.framework/"
	            "IconServices";
	if (!dlopen(path, RTLD_LAZY) && !ak)
		die("load IconServices failed");
	fw_loaded[ak] = 1;
}

static id
icls(const char *n)
{
	id c;

	load_fw(0);
	c = CLS(n);
	if (!c)
		die("missing class: %s", n);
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

	while (l > 1 && d[l - 1] == '/')
		l--;
	if ((unsigned)snprintf(o, c, "%.*s/%s",
	                       (int)(l == 1 && *d == '/' ? 0 : l), d, r) >= c)
		die("path too long");
}

static void
norm_path(const char *p, char *o, size_t c)
{
	char j[PATH_MAX * 2], cwd[PATH_MAX];
	size_t of[512], dp = 0, pos = 0, l;
	const char *s = p, *e;

	if (!p || *p != '/') {
		if (!getcwd(cwd, sizeof(cwd)))
			die("getcwd:");
		if (!p || !*p) {
			s = cwd;
		} else {
			jpath(j, sizeof(j), cwd, p);
			s = j;
		}
	}
	for (; *(s += strspn(s, "/")); s += l) {
		e = strchr(s, '/');
		l = e ? (size_t)(e - s) : strlen(s);
		if (l == 2 && s[0] == '.' && s[1] == '.') {
			if (dp)
				pos = of[--dp];
		} else if (l != 1 || *s != '.') {
			if (dp >= 512 || pos + 1 + l >= c)
				die("path too long");
			of[dp++] = pos;
			o[pos++] = '/';
			memcpy(o + pos, s, l);
			pos += l;
		}
	}
	if (!pos && c < 2)
		die("path too long");
	if (!pos)
		o[pos++] = '/';
	o[pos] = 0;
}

static void
mkd_icon_bytes_free(Bytes *b)
{
	free(b->data);
	b->data = NULL;
	b->len = 0;
}

static int
mkd_icon_read(const char *p, Bytes *o, char *e, size_t c)
{
	int fd;
	size_t pos = 0, sz;
	ssize_t n;
	struct stat st;
	unsigned char *buf;

	o->data = NULL;
	o->len = 0;
	if ((fd = open(p, O_RDONLY | O_CLOEXEC)) < 0)
		return errf(e, c, "open %s", p);
	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
	    (uint64_t)st.st_size > (32u << 20)) {
		close(fd);
		return errf(e, c, "bad size: %s", p);
	}
	sz = (size_t)st.st_size;
	buf = emalloc(sz ? sz : 1);
	while (pos < sz) {
		n = read(fd, buf + pos, sz - pos);
		if (n < 0 && errno == EINTR)
			continue;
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

static int
mkd_icon_write(const char *p, const unsigned char *d, size_t n, char *e,
               size_t c)
{
	char t[PATH_MAX], sum[65];
	int fd, ok;

	if ((unsigned)snprintf(t, sizeof(t), "%s.XXXXXX", p) >= sizeof(t))
		return errf(e, c, "path too long");
	if ((fd = mkstemp(t)) < 0)
		return errf(e, c, "mkstemp %s", p);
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

	if (!mkd_icon_bitmap_read(b->data, b->len, &h))
		return errf(e, c, "bad cache header");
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
	if (!mkd_icon_bitmap_read(b->data, b->len, &h))
		die("bad cache header");
	if (ho)
		*ho = h;
	w = h.width * h.scale;
	ht = h.height * h.scale;
	n = w * ht * 4;
	px = emalloc(n);
	if (!mkd_icon_bitmap_rgba8(b->data, b->len, px, n))
		die("bad pixels");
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

	if (!mkd_icon_bitmap_read(old->data, old->len, &h))
		die("bad cache header");
	o = (Bytes){ ecalloc(old->len, 1), old->len };
	w = (int)(h.width * h.scale);
	ht = (int)(h.height * h.scale);
	d = tgt ? *tgt : CGRectMake(0, 0, w, ht);
	k = fmin(d.size.width / s.size.width, d.size.height / s.size.height);
	px = d.origin.x + (d.size.width - s.size.width * k) / 2.;
	py = d.origin.y + (d.size.height - s.size.height * k) / 2.;
	if (rnd) {
		px = round(px);
		py = round(py);
	}
	if (pl)
		*pl = CGRectMake(px, py, s.size.width * k, s.size.height * k);
	memcpy(o.data, old->data, h.offset);
	if (h.format != MKD_ICON_RGBA16F) {
		cx = mkd_bitmap_ctx((size_t)w, (size_t)ht, 0,
		                    o.data + h.offset);
	} else {
		cs = CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
		cx = CGBitmapContextCreate(o.data + h.offset, (size_t)w,
		                           (size_t)ht, 16, (size_t)w * 8, cs,
		                           0x1101u);
		if (cs)
			CGColorSpaceRelease(cs);
	}
	if (!cx)
		die("bitmap context");
	CGContextSetInterpolationQuality(cx, kCGInterpolationHigh);
	CGContextDrawImage(cx,
	                   CGRectMake(px - s.origin.x * k,
	                              ht - py - (ih - s.origin.y) * k, iw * k,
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

static int
clm_claim(const char *nm)
{
	size_t mask, slot, i, ncap;
	char **ns;

	if (clm.n * 2 >= clm.cap) {
		ncap = clm.cap ? clm.cap * 2 : 256;
		ns = ecalloc(ncap, sizeof(*ns));
		mask = ncap - 1;
		for (i = 0; i < clm.cap; i++) {
			if (!clm.slots[i])
				continue;
			slot = (size_t)cidx_hash(clm.slots[i]) & mask;
			while (ns[slot])
				slot = (slot + 1) & mask;
			ns[slot] = clm.slots[i];
		}
		free(clm.slots);
		clm.slots = ns;
		clm.cap = ncap;
	}
	mask = clm.cap - 1;
	slot = (size_t)cidx_hash(nm) & mask;
	while (clm.slots[slot]) {
		if (!strcmp(clm.slots[slot], nm))
			return 0;
		slot = (slot + 1) & mask;
	}
	clm.slots[slot] = copy_string(nm);
	clm.n++;
	return 1;
}

static void
clm_free(void)
{
	size_t i;

	for (i = 0; i < clm.cap; i++)
		free(clm.slots[i]);
	free(clm.slots);
	clm.slots = NULL;
	clm.n = clm.cap = 0;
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
		return NULL;
	if (x->hcap) {
		mask = x->hcap - 1;
		slot = (size_t)cidx_hash(dig) & mask;
		while ((idx = x->ht[slot])) {
			if (!strcmp(x->v[idx - 1].dig, dig))
				return &x->v[idx - 1].nms;
			slot = (slot + 1) & mask;
		}
	}
	if (!add)
		return NULL;
	if (x->n * 2 >= x->hcap)
		cidx_rehash(x, x->hcap ? x->hcap * 2 : 256);
	if (x->n >= x->cap) {
		x->cap = x->cap ? x->cap * 2 : 32;
		x->v = erealloc(x->v, x->cap * sizeof(*x->v));
	}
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
	p = desc_text(MID(icls("ISIconCache"), "defaultIconCache"));
	while (*p) {
		nl = strchr(p, '\n');
		l = nl ? (size_t)(nl - p) : strlen(p);
		if (l && p[l - 1] == '\r')
			l--;
		if (l >= sizeof(ln))
			l = sizeof(ln) - 1;
		memcpy(ln, p, l);
		ln[l] = 0;
		p = nl ? nl + 1 : p + strlen(p);
		if (mkd_starts(ln, "Item [")) {
			*dig = 0;
		} else {
			ld = ln + strspn(ln, " \t");
			if (mkd_starts(ld, "UUID: "))
				snprintf(dig, sizeof(dig), "%s", ld + 6);
			else if (*dig &&
			         (bm = strstr(ln, "Bitmap filename: ")))
				mkd_vec_add_unique(idx_get(o, dig, 1),
				                   bm + 17);
		}
	}
	objc_autoreleasePoolPop(pl);
}

static id
gen_img(id ic, int sz, double sc, int app, int sel, long bg, id *dout)
{
	id d = MSG2(id, MID(icls("ISImageDescriptor"), "alloc"),
	            "initWithSize:scale:", CGSize, CGSizeMake(sz, sz), double,
	            sc);
	id im;

	MV1(d, "setAppearance:", long, (long)app);
	MV1(d, "setSelectedVariant:", BOOL, (BOOL)sel);
	if (bg)
		MV1(d, "setBackgroundStyle:", long, bg);
	im = MSG1(id, ic, "imageForDescriptor:", id, d);
	if (!im || MB(im, "placeholder"))
		im = MSG1(id, ic, SGEN, id, d);
	if (dout)
		*dout = d;
	else
		MV(d, "release");
	return im;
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

	if (strlen(nm) >= 44 || strlen(bef) != 64)
		die("bad stage entry");
	if (l->n >= l->cap) {
		l->cap = l->cap ? l->cap * 2 : 32;
		l->v = erealloc(l->v, l->cap * sizeof(*l->v));
	}
	r = &l->v[l->n++];
	snprintf(r->nm, sizeof(r->nm), "%s", nm);
	snprintf(r->bef, sizeof(r->bef), "%s", bef);
	mkd_sha256_bytes(d, n, r->aft);
	r->rep = (Bytes){ d, n };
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
	if (!(f = fopen(p, "r")))
		return errf(e, c, "missing manifest.tsv");
	while ((rc = fscanf(f, "%127s", nm)) != EOF) {
		if (rc != 1 || fscanf(f, "%127s%127s", bef, aft) != 2 ||
		    !mkd_icon_valid_name(nm) || strlen(bef) != 64 ||
		    strlen(aft) != 64 || o->n >= 999) {
			errf(e, c, "invalid manifest");
			goto fail;
		}
		if (o->n >= o->cap) {
			o->cap = o->cap ? o->cap * 2 : 32;
			o->v = erealloc(o->v, o->cap * sizeof(*o->v));
		}
		r = &o->v[o->n++];
		memset(r, 0, sizeof(*r));
		memcpy(r->nm, nm, 44);
		memcpy(r->bef, bef, 65);
		memcpy(r->aft, aft, 65);
	}
	if (ferror(f)) {
		errf(e, c, "read manifest");
		goto fail;
	}
	fclose(f);
	return 0;
fail:
	fclose(f);
	recs_free(o);
	return -1;
}

static int
save_stage(const char *out, struct recs *l, char *e, size_t c)
{
	char rd[PATH_MAX], p[PATH_MAX];
	FILE *f;
	size_t i;
	int err;

	if (!l->n)
		return errf(e, c, "no cache entries");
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
	if (!(f = fopen(p, "w")))
		return errf(e, c, "open %s:", p);
	for (i = 0; i < l->n; i++)
		fprintf(f, "%s\t%s\t%s\n", l->v[i].nm, l->v[i].bef,
		        l->v[i].aft);
	err = ferror(f);
	if (fclose(f) != 0)
		err = 1;
	if (err)
		return errf(e, c, "write %s", p);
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
		if (!*arg || *arg == '/')
			return req ? errf(e, esz, "app not found: %s", arg) :
			             0;
		load_fw(1);
		f = MSG1(id, mkd_ws(),
		         "URLForApplicationWithBundleIdentifier:", id,
		         STR(arg));
		if (!f)
			return req ? errf(e, esz, "app not found: %s", arg) :
			             0;
		snprintf(cd, sizeof(cd), "%s", desc_text(MID(f, "path")));
		p = cd;
	}
	if (!mkd_stat_is(p, 0))
		return 0;
	if (!realpath(p, rs) || (n = strlen(rs)) >= c)
		return req ? errf(e, esz, "resolve %s", p) : 0;
	memcpy(o, rs, n + 1);
	jpath(pl, sizeof(pl), o, "Contents/Info.plist");
	if (n < 4 || strcmp(o + n - 4, ".app") != 0 || !mkd_stat_is(pl, 0)) {
		*o = 0;
		return req ? errf(e, esz, "not a .app: %s", p) : 0;
	}
	return 0;
}

static const char *
norm_tgt(const char *t, int is_app, char *buf, size_t cap)
{
	if (!is_app || !strcmp(t, "folder") || mkd_starts(t, "type:") ||
	    mkd_starts(t, "app:") || mkd_ends(t, ".app", 0) || *t == '/')
		return t;
	if ((unsigned)snprintf(buf, cap, "app:%s", t) >= cap)
		die("path too long");
	return buf;
}

static id
target_icon(const char *t, int st, char *e, size_t esz)
{
	id ic = nil, pr;
	char a[PATH_MAX], b[256], *td;

	if (!strcmp(t, "folder")) {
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
			td = mkd_mktemp(NULL, "foldericon-probe", 1);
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
			snprintf(b, sizeof(b), "%s",
			         pr ? desc_text(MID(pr, "digest")) : "");
			rmdir(sub);
			rmdir(td);
			free(td);
			snprintf(a, sizeof(a), "%s",
			         desc_text(MID(ic, "digest")));
			if (pr)
				MV(pr, "release");
			if (!*a || strcmp(a, b) != 0) {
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
		             sizeof(a), e, esz) != 0 ||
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
		    !strcmp(object_getClassName(ic), "ISGenericFolderIcon")) {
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
			snprintf(nm, sizeof(nm), "%s.isdata", desc_text(u));
			mkd_vec_add_unique(o, nm);
		}
		MV(d, "release");
		objc_autoreleasePoolPop(pl);
	}
	if (!idx) {
		idx_rw(&local_idx, 0);
		idx = &local_idx;
	}
	add_v(o, idx_get(idx, desc_text(MID(ic, "digest")), 0));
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
	int err;

	jpath(p, sizeof(p), d, "layout.tsv");
	if (wr) {
		if (so && ll->n > 1)
			qsort(ll->v, ll->n, sizeof(*ll->v), mkd_name_cmp);
		if (!(f = fopen(p, "w")))
			return errf(e, c, "open %s:", p);
		fputs("# name\tpoints@scale\treference x y w h\t"
		      "placed x y w h\tsource\n",
		      f);
		for (i = 0; i < ll->n; i++)
			fprintf(f, "%s\n", ll->v[i]);
		err = ferror(f);
		if (fclose(f) != 0)
			err = 1;
		if (err)
			return errf(e, c, "write %s", p);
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
	int mt = !strcmp(in->mode, "match"), lg = !strcmp(in->mode, "large");
	int rc = -1;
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
	if (!fls.n) {
		errf(e, c, "no images: %s", in->img);
		goto out_err;
	}
	all = ecalloc(fls.n, sizeof(*all));
	for (i = 0; i < fls.n; i++) {
		all[i].img = mkd_image_load(fls.v[i]);
		if (!all[i].img) {
			errf(e, c, "decode");
			goto out_err;
		}
		loaded = i + 1;
		if (mt) {
			px = mkd_image_pixels_limit(all[i].img, &sw, &sh,
			                            8192);
			if (!px) {
				errf(e, c, "measure");
				goto out_err;
			}
			all[i].bd = mkd_image_alpha_bounds(px, (int)sw,
			                                   (int)sh, 128);
			free(px);
			if (CGRectIsEmpty(all[i].bd)) {
				errf(e, c, "no artwork");
				goto out_err;
			}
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
		if (!mkd_icon_valid_name(nm)) {
			errf(e, c, "bad cache name");
			goto out_err;
		}
		jpath(fp, sizeof(fp), st_dir, nm);
		if (!mkd_stat_is(fp, 0))
			continue;
		if (mkd_icon_read(fp, &og, e, c) != 0)
			goto out_err;
		mkd_sha256_bytes(og.data, og.len, sum);
		if (lg) {
			nx = repaint(&og, all[0].img, NULL, NULL, 0, NULL);
			mkd_icon_bytes_free(&og);
			recs_put(ls, nm, sum, nx.data, nx.len);
			continue;
		}
		if (mt) {
			if (cache_bounds_err(&og, &h, &rf, 128, e, c) != 0)
				goto out_err;
		} else {
			if (!mkd_icon_bitmap_read(og.data, og.len, &h)) {
				errf(e, c, "bad header");
				goto out_err;
			}
			rf = CGRectMake(0, 0, h.width * h.scale,
			                h.height * h.scale);
		}
		if (CGRectIsEmpty(rf)) {
			errf(e, c, "empty cache bitmap");
			goto out_err;
		}
		for (j = 0; j < fls.n; j++) {
			k = fmin(rf.size.width / all[j].bd.size.width,
			         rf.size.height / all[j].bd.size.height);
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
		nx = repaint(&og, all[j].img, &rf, mt ? &all[j].bd : NULL, 1,
		             &pl);
		mkd_icon_bytes_free(&og);
		recs_put(ls, nm, sum, nx.data, nx.len);
		pln++;
		vpushf(ll, "%s\t%g@%u\t%g %g %g %g\t%g %g %g %g\t%s", nm,
		       (double)h.width, h.scale, rf.origin.x, rf.origin.y,
		       rf.size.width, rf.size.height, pl.origin.x, pl.origin.y,
		       pl.size.width, pl.size.height, fls.v[j]);
	}
	if (save_stage(out, ls, e, c) != 0)
		goto out_err;
	if (!lg) {
		if (layout_rw(out, NULL, 0, ll, 1, 1, e, c) != 0)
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
	int as = is_app && strcmp(mode_arg, "match") != 0;
	int rc = -1;

	norm_path(img_arg, in.img, sizeof(in.img));
	norm_path(out_arg, out, sizeof(out));
	if (is_app) {
		if (app_path(tgt_arg, 1, p, sizeof(p), e, esz) != 0)
			return -1;
		snprintf(in.mode, sizeof(in.mode), "%s",
		         as ? mode_arg : "match");
		snprintf(in.tgt, sizeof(in.tgt), as ? "%s" : "app:%s", p);
	} else {
		snprintf(in.mode, sizeof(in.mode), "%s", mode_arg);
		snprintf(in.tgt, sizeof(in.tgt), "%s", tgt_arg);
	}
	if (as ? strcmp(mode_arg, "large") != 0 :
	         (strcmp(in.mode, "match") != 0 &&
	          strcmp(in.mode, "canvas") != 0))
		return errf(e, esz, "invalid fit/size mode");
	if (mkd_stat_is(out, 0))
		return errf(e, esz, "stage dir exists: %s", out);
	if (as)
		snprintf(p2, sizeof(p2), "app:%s", p);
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
	int err;

	read_recs(d, &rs, NULL, 0);
	for (i = 0; i < drop->n; i++)
		if (!rep_path(p, d, drop->v[i]))
			unlink(p);
	jpath(p, sizeof(p), d, "layout.tsv");
	if (mkd_stat_is(p, 0)) {
		layout_rw(d, drop, 0, &ll, 0, 0, NULL, 0);
		layout_rw(d, NULL, 0, &ll, 1, 0, NULL, 0);
		vfree(&ll);
	}
	jpath(p, sizeof(p), d, "manifest.tsv");
	if (!(f = fopen(p, "w")))
		die("open %s:", p);
	for (i = 0; i < rs.n; i++)
		if (!mkd_vec_has(drop, rs.v[i].nm))
			fprintf(f, "%s\t%s\t%s\n", rs.v[i].nm, rs.v[i].bef,
			        rs.v[i].aft);
	err = ferror(f);
	if (fclose(f) != 0)
		err = 1;
	if (err)
		die("write %s", p);
	recs_free(&rs);
}

static void
calc_mom(const unsigned char *px, int w, int h, double m[3])
{
	int x, y;
	double a;

	m[0] = m[1] = m[2] = 0;
	for (y = 0; y < h; y++) {
		for (x = 0; x < w; x++) {
			a = px[((size_t)y * (size_t)w + x) * 4 + 3];
			m[0] += a;
			m[1] += a * (x + .5);
			m[2] += a * (y + .5);
		}
	}
	if (m[0] > 0) {
		m[1] /= m[0];
		m[2] /= m[0];
	}
}

static void
check_size(const char *d)
{
	struct {
		char nm[44], src[PATH_MAX];
		CGRect r, ap;
	} *pl = NULL;
	struct {
		char nm[PATH_MAX];
		CGRect bd;
		double m[3];
	} *cs = NULL;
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
	if (!(f = fopen(p, "r")))
		die("missing layout");
	while (fgets(ln, sizeof(ln), f)) {
		mkd_chomp(ln);
		if (!*ln || *ln == '#')
			continue;
		f1 = strchr(ln, '\t');
		f2 = f1 ? strchr(f1 + 1, '\t') : NULL;
		f3 = f2 ? strchr(f2 + 1, '\t') : NULL;
		f4 = f3 ? strchr(f3 + 1, '\t') : NULL;
		if (!f4 || (size_t)(f1 - ln) >= 44 ||
		    strlen(f4 + 1) >= PATH_MAX ||
		    sscanf(f2 + 1, "%lf%lf%lf%lf", v, v + 1, v + 2, v + 3) !=
		            4 ||
		    sscanf(f3 + 1, "%lf%lf%lf%lf", v + 4, v + 5, v + 6,
		           v + 7) != 4)
			continue;
		if (np >= pc) {
			pc = pc ? pc * 2 : 32;
			pl = erealloc(pl, pc * sizeof(*pl));
		}
		snprintf(pl[np].nm, sizeof(pl[np].nm), "%.*s", (int)(f1 - ln),
		         ln);
		snprintf(pl[np].src, sizeof(pl[np].src), "%s", f4 + 1);
		pl[np].r = CGRectMake(v[4], v[5], v[6], v[7]);
		pl[np].ap = CGRectMake(v[0], v[1], v[2], v[3]);
		np++;
	}
	fclose(f);
	read_recs(d, &rs, NULL, 0);
	for (i = 0; i < rs.n; i++) {
		const struct rec *r = &rs.v[i];
		if (rep_path(p, d, r->nm))
			die("path too long");
		mkd_icon_read(p, &nw, NULL, 0);
		px = cache_px(&nw, &h, NULL, 0);
		mkd_icon_bytes_free(&nw);
		w = (int)(h.width * h.scale);
		ht = (int)(h.height * h.scale);
		for (pi = 0; pi < np && strcmp(pl[pi].nm, r->nm) != 0; pi++)
			;
		if (pi == np)
			die("no layout: %s", r->nm);
		a = pl[pi].ap;
		pr = pl[pi].r;
		if (CGRectIsEmpty(a))
			die("no body");
		l = pr.origin.x - a.origin.x;
		t = pr.origin.y - a.origin.y;
		rr = CGRectGetMaxX(a) - CGRectGetMaxX(pr);
		bb = CGRectGetMaxY(a) - CGRectGetMaxY(pr);
		for (ci = 0; ci < nc && strcmp(cs[ci].nm, pl[pi].src) != 0;
		     ci++)
			;
		if (ci == nc) {
			if (!(cg = mkd_image_load(pl[pi].src)))
				die("decode %s", pl[pi].src);
			if (!(spx = mkd_image_pixels_limit(cg, &sw, &sh,
			                                   8192)))
				die("measure %s", pl[pi].src);
			CGImageRelease(cg);
			if (nc >= cc) {
				cc = cc ? cc * 2 : 32;
				cs = erealloc(cs, cc * sizeof(*cs));
			}
			ci = nc++;
			snprintf(cs[ci].nm, sizeof(cs[ci].nm), "%s",
			         pl[pi].src);
			cs[ci].bd = mkd_image_alpha_bounds(spx, (int)sw,
			                                   (int)sh, 128);
			if (CGRectIsEmpty(cs[ci].bd))
				die("no artwork: %s", pl[pi].src);
			calc_mom(spx, (int)sw, (int)sh, cs[ci].m);
			free(spx);
		}
		k = pr.size.width / cs[ci].bd.size.width;
		calc_mom(px, w, ht, m);
		off = hypot(m[1] - (pr.origin.x +
		                    (cs[ci].m[1] - cs[ci].bd.origin.x) * k),
		            m[2] - (pr.origin.y +
		                    (cs[ci].m[2] - cs[ci].bd.origin.y) * k));
		ms = m[0] / (cs[ci].m[0] * k * k);
		ok = (fabs(pr.size.width - a.size.width) < .01 ||
		      fabs(pr.size.height - a.size.height) < .01) &&
		     l >= -.5 && t >= -.5 && rr >= -.5 && bb >= -.5 &&
		     fabs(l - rr) <= 1. && fabs(t - bb) <= 1. && off <= .5 &&
		     fabs(ms - 1.) <= .05;
		b = mkd_image_alpha_bounds(px, w, ht, 128);
		free(px);
		gd += (size_t)ok;
		printf("%dpt@%ux %.8s: ref (%g,%g) %gx%g plan (%g,%g) %gx%g "
		       "got (%g,%g) %gx%g off %g mass x%g %s\n",
		       (int)h.width, h.scale, r->nm, a.origin.x, a.origin.y,
		       a.size.width, a.size.height, pr.origin.x, pr.origin.y,
		       pr.size.width, pr.size.height, b.origin.x, b.origin.y,
		       b.size.width, b.size.height, off, ms,
		       ok ? "OK" : "FAIL");
	}
	if (gd != rs.n)
		die("size audit failed (%zu/%zu)", gd, rs.n);
	printf("PASS: %zu bitmaps verified.\n", gd);
	free(cs);
	free(pl);
	recs_free(&rs);
}

static int
batch_apply(int i, struct bctx *b, char *e, size_t c)
{
	const char *st_dir = mkd_icon_store(), *nm;
	char d[PATH_MAX], p[PATH_MAX], q[PATH_MAX], tmpnm[64], sum[65];
	struct recs rs = { 0 };
	struct stat own, st;
	Bytes by = { 0 };
	Hdr h;
	const struct rec *r;
	size_t k, cnt = 0;
	int fd, sfd = -1, pr, fr, ok, has_tmp = 0;

	b->cnt[i] = 0;
	if (!strcmp(st_dir, MKD_ICON_STORE_DEFAULT) && geteuid() != 0)
		return errf(e, c, "root required");
	norm_path(b->av[i + 2], d, sizeof(d));
	if (read_recs(d, &rs, e, c) < 0)
		return -1;
	if ((sfd = open(st_dir, O_DIRECTORY | O_CLOEXEC)) < 0 ||
	    fstat(sfd, &own)) {
		errf(e, c, "open store");
		goto ef;
	}
	for (k = 0; k < rs.n; k++) {
		r = &rs.v[k];
		nm = r->nm;
		pthread_mutex_lock(&clk);
		fr = clm_claim(nm);
		pthread_mutex_unlock(&clk);
		if (!fr)
			continue;
		pr = !fstatat(sfd, nm, &st, AT_SYMLINK_NOFOLLOW);
		if (!pr && errno != ENOENT) {
			errf(e, c, "stat %s: %s", nm, strerror(errno));
			goto ef;
		}
		if (pr && (!S_ISREG(st.st_mode) || st.st_nlink != 1)) {
			errf(e, c, "bad %s", nm);
			goto ef;
		}
		if (rep_path(p, d, nm)) {
			errf(e, c, "path too long");
			goto ef;
		}
		if (mkd_icon_read(p, &by, e, c) < 0)
			goto ef;
		mkd_sha256_bytes(by.data, by.len, sum);
		if (strcmp(sum, r->aft) != 0 ||
		    !mkd_icon_bitmap_read(by.data, by.len, &h)) {
			errf(e, c, "bad staged file: %s", nm);
			goto ef;
		}
		snprintf(tmpnm, sizeof(tmpnm), ".mkd-%d-%d-%zu.tmp",
		         (int)getpid(), i, k);
		jpath(q, sizeof(q), st_dir, tmpnm);
		if (clonefileat(AT_FDCWD, p, sfd, tmpnm, CLONE_NOFOLLOW)) {
			if ((fd = openat(sfd, tmpnm, OEXCL, 0644)) < 0) {
				errf(e, c, "open %s", nm);
				goto ef;
			}
			has_tmp = 1;
			ok = !mkd_write_all(fd, by.data, by.len) &&
			     !fsetxattr(fd, MKD_ICON_XATTR, r->aft, 64, 0, 0);
			ok = !close(fd) && ok;
			mkd_icon_bytes_free(&by);
			if (!ok) {
				errf(e, c, "write %s", nm);
				goto ef;
			}
		} else {
			has_tmp = 1;
			if (fstatat(sfd, tmpnm, &st, AT_SYMLINK_NOFOLLOW) ||
			    !S_ISREG(st.st_mode) ||
			    st.st_size != (off_t)by.len) {
				errf(e, c, "bad staged file: %s", nm);
				goto ef;
			}
			mkd_icon_bytes_free(&by);
			if (!mkd_icon_has_xattr(q, r->aft) &&
			    setxattr(q, MKD_ICON_XATTR, r->aft, 64, 0,
			             XATTR_NOFOLLOW)) {
				errf(e, c, "xattr %s", nm);
				goto ef;
			}
		}
		if (fchownat(sfd, tmpnm, own.st_uid, own.st_gid,
		             AT_SYMLINK_NOFOLLOW) ||
		    fchmodat(sfd, tmpnm, 0644, AT_SYMLINK_NOFOLLOW)) {
			errf(e, c, "chmod %s", nm);
			goto ef;
		}
		if (renameat(sfd, tmpnm, sfd, nm)) {
			errf(e, c, "rename %s", nm);
			goto ef;
		}
		has_tmp = 0;
		cnt++;
	}
	close(sfd);
	recs_free(&rs);
	b->cnt[i] = cnt;
	return 0;
ef:
	if (sfd >= 0 && has_tmp)
		unlinkat(sfd, tmpnm, 0);
	mkd_icon_bytes_free(&by);
	recs_free(&rs);
	if (sfd >= 0)
		close(sfd);
	return -1;
}

static void
par_w(void *raw, size_t x)
{
	struct bctx *b = raw;
	char *eb = b->errs + x * MKD_ICON_ERRSZ;

	if (batch_apply((int)x, b, eb, MKD_ICON_ERRSZ) < 0 && !*eb)
		errf(eb, MKD_ICON_ERRSZ, "failed");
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
			if (batch_apply(i, b, e, MKD_ICON_ERRSZ) < 0)
				die("%s", e);
		return;
	}
	b->errs = ecalloc((size_t)n, MKD_ICON_ERRSZ);
	dispatch_apply_f((size_t)n, dispatch_get_global_queue(25, 0), b,
	                 par_w);
	for (i = 0; i < n; i++)
		if (b->errs[i * MKD_ICON_ERRSZ])
			die("%s", b->errs + i * MKD_ICON_ERRSZ);
	free(b->errs);
}

static int
unlink_tagged_entry(int sfd, const char *dir_path, const char *nm, char *err,
                    size_t cap)
{
	struct stat sb;
	char p[PATH_MAX];
	size_t l;

	if (!mkd_icon_valid_name(nm))
		return errf(err, cap, "bad name: %s", nm ? nm : "");
	if (fstatat(sfd, nm, &sb, AT_SYMLINK_NOFOLLOW))
		return errno == ENOENT ? 0 :
		                         errf(err, cap, "stat %s: %s", nm,
		                              strerror(errno));
	if (!S_ISREG(sb.st_mode))
		return errf(err, cap, "not a regular file: %s", nm);
	l = strlen(dir_path);
	while (l > 1 && dir_path[l - 1] == '/')
		l--;
	if ((unsigned)snprintf(p, sizeof(p), "%.*s/%s",
	                       (int)(l == 1 && *dir_path == '/' ? 0 : l),
	                       dir_path, nm) >= sizeof(p))
		return errf(err, cap, "path too long: %s", nm);
	if (!mkd_icon_has_xattr(p, 0))
		return 0;
	if (unlinkat(sfd, nm, 0))
		return errno == ENOENT ? 0 : errf(err, cap, "unlink %s", nm);
	return 1;
}

static void
reset_themed(void)
{
	const char *st_dir = mkd_icon_store();
	struct vec nms = { 0 };
	struct stat sb;
	struct dirent *de;
	DIR *dp;
	char p[PATH_MAX];
	size_t i, rm = 0;
	int dfd;

	if (!strcmp(st_dir, MKD_ICON_STORE_DEFAULT) && geteuid() != 0)
		die("root required");
	if (!(dp = opendir(st_dir))) {
		if (errno != ENOENT)
			die("open store");
		printf("Removed 0 cache bitmaps.\n");
		return;
	}
	dfd = dirfd(dp);
	while ((de = readdir(dp))) {
		if (!mkd_icon_valid_name(de->d_name))
			continue;
		if (de->d_type != DT_UNKNOWN && de->d_type != DT_REG)
			continue;
		if (de->d_type == DT_UNKNOWN &&
		    (fstatat(dfd, de->d_name, &sb, AT_SYMLINK_NOFOLLOW) ||
		     !S_ISREG(sb.st_mode)))
			continue;
		jpath(p, sizeof(p), st_dir, de->d_name);
		if (mkd_icon_has_xattr(p, 0))
			vpush(&nms, de->d_name);
	}
	for (i = 0; i < nms.n; i++)
		if (unlinkat(dfd, nms.v[i], 0) == 0)
			rm++;
	closedir(dp);
	vfree(&nms);
	printf("Removed %zu cache bitmaps.\n", rm);
}

static int
any_themed(const char *st_dir)
{
	const char *p, *nl, *ld, *bm;
	char ln[1024], p2[PATH_MAX];
	int in_item = 0, found = 0;
	void *pl = objc_autoreleasePoolPush();
	size_t l;

	p = desc_text(MID(icls("ISIconCache"), "defaultIconCache"));
	while (*p && !found) {
		nl = strchr(p, '\n');
		l = nl ? (size_t)(nl - p) : strlen(p);
		if (l && p[l - 1] == '\r')
			l--;
		if (l >= sizeof(ln))
			l = sizeof(ln) - 1;
		memcpy(ln, p, l);
		ln[l] = 0;
		p = nl ? nl + 1 : p + strlen(p);
		if (mkd_starts(ln, "Item [")) {
			in_item = 0;
		} else {
			ld = ln + strspn(ln, " \t");
			if (mkd_starts(ld, "UUID: ")) {
				in_item = ld[6] != '\0';
			} else if (in_item &&
			           (bm = strstr(ln, "Bitmap filename: "))) {
				jpath(p2, sizeof(p2), st_dir, bm + 17);
				if (mkd_icon_has_xattr(p2, 0))
					found = 1;
			}
		}
	}
	objc_autoreleasePoolPop(pl);
	return found;
}

int
mkd_icon_main(int argc, char **argv, int is_app)
{
	struct {
		char *t, dig[256];
	} *dg = NULL;
	void *pl = objc_autoreleasePoolPush();
	const char *cmd = argc > 1 ? argv[1] : "";
	const char *st_dir = mkd_icon_store(), *tg;
	char p[PATH_MAX], p2[PATH_MAX], out[PATH_MAX], *end = NULL;
	struct vec nms = { 0 }, *lv;
	struct bctx bc = { argv, NULL, NULL };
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

	if (!strcmp(cmd, "apply") && argc >= 3) {
		n = argc - 2;
		bc.cnt = ecalloc((size_t)n, sizeof(size_t));
		run_batch(&bc, n, !is_app);
		for (k = 0; k < n; k++)
			printf("Replaced %zu cache bitmaps.\n", bc.cnt[k]);
		free(bc.cnt);
		clm_free();
	} else if (!strcmp(cmd, "check-size") && argc == 3) {
		norm_path(argv[2], p, sizeof(p));
		check_size(p);
	} else if (!strcmp(cmd, "prepare") && argc >= 4 + is_app &&
	           argc <= 6) {
		const char *tgt_arg =
			is_app ? argv[2] : (argc == 6 ? argv[5] : "folder");
		const char *img_arg = argv[2 + is_app];
		const char *out_arg = argv[3 + is_app];
		const char *mode_arg =
			is_app ? (argc >= 6 ? argv[5] : "large") :
				 (argc >= 5 ? argv[4] : "match");
		prepare_one(is_app, tgt_arg, img_arg, out_arg, mode_arg, NULL,
		            0, NULL, 0);
	} else if (!strcmp(cmd, "prepare-batch") && argc >= 6 &&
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
	} else if (!strcmp(cmd, "inspect") &&
	           (is_app ? argc == 3 : argc <= 3)) {
		tg = is_app ? norm_tgt(argv[2], 1, p2, sizeof(p2)) :
		              (argc == 3 ? argv[2] : "folder");
		target_names(tg, is_app ? 0 : 2, NULL, &nms, NULL, 0);
		for (i = 0; i < nms.n; i++) {
			if (is_app) {
				printf("%s/%s\n", st_dir, nms.v[i]);
				continue;
			}
			jpath(p, sizeof(p), st_dir, nms.v[i]);
			printf("%s", p);
			if (mkd_stat_is(p, 0)) {
				mkd_icon_read(p, &b, NULL, 0);
				cache_px(&b, &h, &r, 128);
				mkd_icon_bytes_free(&b);
				printf("\t%dpt@%ux\tbody %g,%g %gx%g",
				       (int)h.width, h.scale, r.origin.x,
				       r.origin.y, r.size.width,
				       r.size.height);
			}
			putchar('\n');
		}
	} else if (!strcmp(cmd, "reset-themed") && argc == 2) {
		reset_themed();
	} else if (!strcmp(cmd, "reset-list") && argc >= 3) {
		idx_rw(&idx, 0);
		for (k = 2; k < argc; k++) {
			void *ipl = objc_autoreleasePoolPush();
			tg = norm_tgt(argv[k], is_app, p, sizeof(p));
			if ((ic = target_icon(tg, 0, NULL, 0))) {
				add_v(&nms,
				      idx_get(&idx,
				              desc_text(MID(ic, "digest")),
				              0));
				MV(ic, "release");
			}
			objc_autoreleasePoolPop(ipl);
		}
		idx_rw(&idx, 1);
		if (nms.n > 1)
			qsort(nms.v, nms.n, sizeof(*nms.v), mkd_name_cmp);
		for (i = 0; i < nms.n; i++) {
			if (!mkd_icon_valid_name(nms.v[i]))
				continue;
			jpath(p2, sizeof(p2), st_dir, nms.v[i]);
			if (!lstat(p2, &sb) && S_ISREG(sb.st_mode) &&
			    mkd_icon_has_xattr(p2, 0))
				printf("%s\n", nms.v[i]);
		}
	} else if (!strcmp(cmd, "reset-delete") && argc >= 3) {
		for (k = 2; k < argc; k++)
			mkd_vec_add_unique(&nms, argv[k]);
		if (!strcmp(st_dir, MKD_ICON_STORE_DEFAULT) && geteuid() != 0)
			die("root required");
		if ((dfd = open(st_dir, O_DIRECTORY | O_CLOEXEC)) < 0)
			die("open store");
		for (i = 0; i < nms.n; i++) {
			fr = unlink_tagged_entry(dfd, st_dir, nms.v[i], NULL,
			                         0);
			rm += (size_t)(fr > 0);
		}
		close(dfd);
		printf("Deleted %zu cache bitmaps.\n", rm);
	} else if (!strcmp(cmd, "render") &&
	           (is_app ? argc == 4 : argc >= 3 && argc <= 5)) {
		if (!is_app && argc >= 4) {
			errno = 0;
			rsz = strtol(argv[3], &end, 10);
			if (!*argv[3] || !end || *end || errno == ERANGE ||
			    rsz <= 0 || rsz > INT_MAX)
				die("bad size");
		}
		if (is_app) {
			snprintf(p, sizeof(p), "app:%s", argv[2]);
			norm_path(argv[3], out, sizeof(out));
		} else {
			norm_path(argv[2], out, sizeof(out));
			snprintf(p, sizeof(p), "%s",
			         argc == 5 ? argv[4] : "folder");
		}
		ic = target_icon(p, 1, NULL, 0);
		if (!ic || !mkd_responds(ic, SGEN))
			die("missing API: %s", SGEN);
		im = gen_img(ic, (int)rsz, 1., 0, 0, 0, NULL);
		cg = im ? MSG(CGImageRef, im, "CGImage") : NULL;
		if (!cg)
			die("render");
		ok = !mkd_image_write_png(cg, out);
		MV(ic, "release");
		if (!ok)
			die("PNG failed");
		printf("Rendered: %s\n", out);
	} else if (!strcmp(cmd, "forget") && argc >= 4) {
		norm_path(argv[2], p, sizeof(p));
		for (k = 3; k < argc; k++)
			mkd_vec_add_unique(&nms, argv[k]);
		forget_stage(p, &nms);
	} else if (!strcmp(cmd, "status") && argc >= 3) {
		idx_rw(&idx, 0);
		for (k = 2; k < argc; k++) {
			void *ipl = objc_autoreleasePoolPush();
			tg = norm_tgt(argv[k], is_app, p, sizeof(p));
			for (i = 0; i < nd && strcmp(dg[i].t, tg) != 0; i++)
				;
			if (i == nd) {
				ic = target_icon(tg, 0, NULL, 0);
				if (nd >= dc) {
					dc = dc ? dc * 2 : 32;
					dg = erealloc(dg, dc * sizeof(*dg));
				}
				dg[nd].t = copy_string(tg);
				snprintf(dg[nd].dig, sizeof(dg[nd].dig), "%s",
				         ic ? desc_text(MID(ic, "digest")) :
				              "");
				nd++;
				if (ic)
					MV(ic, "release");
			}
			lv = idx_get(&idx, dg[i].dig, 0);
			tot = th = 0;
			for (j = 0; lv && j < lv->n; j++) {
				jpath(p2, sizeof(p2), st_dir, lv->v[j]);
				if (!lstat(p2, &sb) && S_ISREG(sb.st_mode)) {
					tot++;
					th += (size_t)mkd_icon_has_xattr(p2,
					                                 0);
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
	} else if (!strcmp(cmd, "any-themed") && argc == 2) {
		int found = any_themed(st_dir);
		vfree(&nms);
		objc_autoreleasePoolPop(pl);
		return found ? 0 : 1;
	} else {
		die("usage: %s prepare|prepare-batch|apply|forget|check-size|"
		    "status|reset-themed|reset-list|reset-delete|render|"
		    "inspect ...",
		    argv0);
	}
	vfree(&nms);
	objc_autoreleasePoolPop(pl);
	return 0;
}
