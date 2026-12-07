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
	struct cidx claimed;
};

static pthread_mutex_t clk = PTHREAD_MUTEX_INITIALIZER;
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

static int
jpath_err(char *o, size_t c, const char *d, const char *r, char *e, size_t ec)
{
	size_t l = strlen(d);

	while (l > 1 && d[l - 1] == '/')
		l--;
	if ((unsigned)snprintf(o, c, "%.*s/%s",
	                       (int)(l == 1 && *d == '/' ? 0 : l), d, r) >= c)
		return errf(e, ec, "path too long");
	return 0;
}

static void
jpath(char *o, size_t c, const char *d, const char *r)
{
	(void)jpath_err(o, c, d, r, NULL, 0);
}

static int
require_store_root(const char *st_dir, char *e, size_t c)
{
	if (!strcmp(st_dir, MKD_ICON_STORE_DEFAULT) && geteuid() != 0)
		return errf(e, c, "root required");
	return 0;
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
mkd_icon_read_fd(int fd, const char *p, Bytes *o, char *e, size_t c)
{
	size_t pos = 0, sz;
	ssize_t n;
	struct stat st;
	unsigned char *buf;

	o->data = NULL;
	o->len = 0;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
	    (uint64_t)st.st_size > (32u << 20))
		return errf(e, c, "bad size: %s", p);
	sz = (size_t)st.st_size;
	buf = emalloc(sz ? sz : 1);
	while (pos < sz) {
		n = read(fd, buf + pos, sz - pos);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0) {
			free(buf);
			return errf(e, c, "read %s", p);
		}
		pos += (size_t)n;
	}
	o->data = buf;
	o->len = sz;
	return 0;
}

static int
mkd_icon_read(const char *p, Bytes *o, char *e, size_t c)
{
	int fd, rc;

	o->data = NULL;
	o->len = 0;
	if ((fd = open(p, O_RDONLY | O_CLOEXEC)) < 0)
		return errf(e, c, "open %s", p);
	rc = mkd_icon_read_fd(fd, p, o, e, c);
	close(fd);
	return rc;
}

static int
mkd_icon_write(const char *p, const unsigned char *d, size_t n,
               const char *pre_sum, char *e, size_t c)
{
	char t[PATH_MAX], sum_buf[65];
	const char *sum = pre_sum;
	int fd, ok;

	if ((unsigned)snprintf(t, sizeof(t), "%s.XXXXXX", p) >= sizeof(t))
		return errf(e, c, "path too long");
	if ((fd = mkstemp(t)) < 0)
		return errf(e, c, "mkstemp %s", p);
	if (!sum) {
		mkd_sha256_bytes(d, n, sum_buf);
		sum = sum_buf;
	}
	ok = !mkd_write_all(fd, d, n) && !fchmod(fd, 0644) &&
	     !fsetxattr(fd, MKD_ICON_XATTR, sum, 64, 0, 0);
	ok = !close(fd) && ok;
	if (!ok || rename(t, p)) {
		unlink(t);
		return errf(e, c, "finish %s", p);
	}
	return 0;
}

static unsigned char *
cache_decode_rgba(const Bytes *b, Hdr *ho, size_t *wo, size_t *hto, char *e,
                  size_t c)
{
	Hdr h = { 0 };
	size_t w, ht, n;
	unsigned char *px;

	if (!mkd_icon_bitmap_read(b->data, b->len, &h)) {
		errf(e, c, "bad cache header");
		return NULL;
	}
	if (ho)
		*ho = h;
	w = h.width * h.scale;
	ht = h.height * h.scale;
	n = w * ht * 4;
	px = emalloc(n);
	if (!mkd_icon_bitmap_rgba8(b->data, b->len, px, n)) {
		free(px);
		errf(e, c, "bad pixels");
		return NULL;
	}
	if (wo)
		*wo = w;
	if (hto)
		*hto = ht;
	return px;
}

static int
cache_bounds_err(const Bytes *b, Hdr *ho, CGRect *bo, int ma, char *e,
                 size_t c)
{
	size_t w = 0, ht = 0;
	unsigned char *px = cache_decode_rgba(b, ho, &w, &ht, e, c);

	if (!px)
		return -1;
	*bo = mkd_image_alpha_bounds(px, (int)w, (int)ht, ma);
	free(px);
	return 0;
}

static int
repaint(const Bytes *old, CGImageRef img, const CGRect *tgt, const CGRect *bd,
        int rnd, Bytes *out, char *e, size_t c)
{
	Hdr h = { 0 };
	Bytes o;
	int w, ht;
	CGColorSpaceRef cs;
	CGContextRef cx;
	double iw = CGImageGetWidth(img), ih = CGImageGetHeight(img), k, px,
	       py;
	CGRect s = bd ? *bd : CGRectMake(0, 0, iw, ih), d;

	out->data = NULL;
	out->len = 0;
	if (!mkd_icon_bitmap_read(old->data, old->len, &h))
		return errf(e, c, "bad cache header");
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
	if (!cx) {
		free(o.data);
		return errf(e, c, "bitmap context");
	}
	CGContextSetInterpolationQuality(cx, kCGInterpolationHigh);
	CGContextDrawImage(cx,
	                   CGRectMake(px - s.origin.x * k,
	                              ht - py - (ih - s.origin.y) * k, iw * k,
	                              ih * k),
	                   img);
	CGContextRelease(cx);
	*out = o;
	return 0;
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
cache_desc_walk(int (*cb)(const char *dig, const char *bm, void *ctx),
                void *ctx)
{
	const char *p, *nl, *ld, *bm;
	char dig[256] = "", ln[1024];
	size_t l;
	void *pl = objc_autoreleasePoolPush();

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
			         (bm = strstr(ln, "Bitmap filename: ")) &&
			         cb(dig, bm + 17, ctx))
				break;
		}
	}
	objc_autoreleasePoolPop(pl);
}

static int
idx_add_cb(const char *dig, const char *bm, void *ctx)
{
	mkd_vec_add_unique(idx_get((struct cidx *)ctx, dig, 1), bm);
	return 0;
}

static void
idx_rw(struct cidx *o, int fr)
{
	size_t i;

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
	cache_desc_walk(idx_add_cb, o);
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
	free(rs->v);
	memset(rs, 0, sizeof(*rs));
}

static int
recs_put(struct recs *l, const char *nm, const char *bef, const char *aft,
         char *e, size_t c)
{
	struct rec *r;

	if (strlen(nm) >= 44 || strlen(bef) != 64 || strlen(aft) != 64)
		return errf(e, c, "bad stage entry");
	if (l->n >= l->cap) {
		l->cap = l->cap ? l->cap * 2 : 32;
		l->v = erealloc(l->v, l->cap * sizeof(*l->v));
	}
	r = &l->v[l->n++];
	snprintf(r->nm, sizeof(r->nm), "%s", nm);
	snprintf(r->bef, sizeof(r->bef), "%s", bef);
	snprintf(r->aft, sizeof(r->aft), "%s", aft);
	return 0;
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
write_manifest(const char *dir, const struct recs *l, const struct vec *drop,
               char *e, size_t c)
{
	char p[PATH_MAX];
	FILE *f;
	size_t i;
	int err;

	jpath(p, sizeof(p), dir, "manifest.tsv");
	if (!(f = fopen(p, "w")))
		return errf(e, c, "open %s:", p);
	for (i = 0; i < l->n; i++)
		if (!drop || !mkd_vec_has(drop, l->v[i].nm))
			fprintf(f, "%s\t%s\t%s\n", l->v[i].nm, l->v[i].bef,
			        l->v[i].aft);
	err = ferror(f);
	if (fclose(f) != 0)
		err = 1;
	return err ? errf(e, c, "write %s", p) : 0;
}

static int
save_stage(const char *out, struct recs *l, char *e, size_t c)
{
	if (!l->n)
		return errf(e, c, "no cache entries");
	if (l->n > 1)
		qsort(l->v, l->n, sizeof(*l->v), rcmp);
	return write_manifest(out, l, NULL, e, c);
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
icon_for_path(const char *path)
{
	return MSG1(
		id, MID(icls("ISIcon"), "alloc"), "initWithURL:", id,
		MSG1(id, icls("NSURL"), "fileURLWithPath:", id, STR(path)));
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
			pr = icon_for_path(sub);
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
		ic = icon_for_path(a);
	} else {
		if (!mkd_stat_is(t, 0)) {
			if (st)
				errf(e, esz, "not found: %s", t);
			return nil;
		}
		ic = icon_for_path(t);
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
image_dims(const char *path, double *w, double *h)
{
	CFURLRef url;
	CGImageSourceRef src;
	CFDictionaryRef props;
	CFNumberRef nw, nh;
	double dw = 0, dh = 0;
	int ok = 0;

	if (!path || !*path ||
	    !(url = CFURLCreateFromFileSystemRepresentation(
		      NULL, (const UInt8 *)path, (CFIndex)strlen(path), 0)))
		return 0;
	src = CGImageSourceCreateWithURL(url, NULL);
	CFRelease(url);
	if (!src)
		return 0;
	props = CGImageSourceCopyPropertiesAtIndex(src, 0, NULL);
	CFRelease(src);
	if (props) {
		nw = CFDictionaryGetValue(props, kCGImagePropertyPixelWidth);
		nh = CFDictionaryGetValue(props, kCGImagePropertyPixelHeight);
		ok = nw && nh &&
		     CFNumberGetValue(nw, kCFNumberDoubleType, &dw) &&
		     CFNumberGetValue(nh, kCFNumberDoubleType, &dh) &&
		     dw > 0 && dh > 0;
		CFRelease(props);
	}
	if (ok) {
		*w = dw;
		*h = dh;
	}
	return ok;
}

static int
write_plan(const char *out, const struct fit *in, const struct vec *nms,
           struct recs *ls, int verbose, char *e, size_t c)
{
	struct vec es = { 0 }, fls = { 0 };
	struct {
		CGImageRef img;
		CGRect bd;
		int measured;
	} *all = NULL;
	size_t i, j, sw, sh, bi, li;
	int mt = !strcmp(in->mode, "match"), lg = !strcmp(in->mode, "large");
	int rc = -1, srcs_ready = 0, stage_made = 0;
	char fp[PATH_MAX], rd[PATH_MAX], sp[PATH_MAX], sum[65], aft[65];
	const char *st_dir = mkd_icon_store(), *dt, *nm;
	unsigned char *px;
	Bytes og = { 0 }, nx = { 0 };
	Hdr h;
	CGRect rf;
	double bk, lk, k, iw, ih;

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
		if (!srcs_ready) {
			for (j = 0; j < (lg ? 1 : fls.n); j++) {
				if (!mt && !lg &&
				    image_dims(fls.v[j], &iw, &ih)) {
					all[j].bd = CGRectMake(0, 0, iw, ih);
					all[j].measured = 1;
					continue;
				}
				all[j].img = mkd_image_load(fls.v[j]);
				if (!all[j].img) {
					errf(e, c, "decode");
					goto out_err;
				}
				if (mt) {
					px = mkd_image_pixels_limit(
						all[j].img, &sw, &sh, 8192);
					if (!px) {
						errf(e, c, "measure");
						goto out_err;
					}
					all[j].bd = mkd_image_alpha_bounds(
						px, (int)sw, (int)sh, 128);
					free(px);
					if (CGRectIsEmpty(all[j].bd)) {
						errf(e, c, "no artwork");
						goto out_err;
					}
				} else {
					all[j].bd = CGRectMake(
						0, 0,
						CGImageGetWidth(all[j].img),
						CGImageGetHeight(all[j].img));
				}
				all[j].measured = 1;
			}
			srcs_ready = 1;
		}
		if (mkd_icon_read(fp, &og, e, c) != 0)
			goto out_err;
		mkd_sha256_bytes(og.data, og.len, sum);
		if (lg) {
			if (repaint(&og, all[0].img, NULL, NULL, 0, &nx, e,
			            c) != 0)
				goto out_err;
		} else {
			if (mt) {
				if (cache_bounds_err(&og, &h, &rf, 128, e,
				                     c) != 0)
					goto out_err;
			} else {
				if (!mkd_icon_bitmap_read(og.data, og.len,
				                          &h)) {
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
				         rf.size.height /
				                 all[j].bd.size.height);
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
			if (!all[j].img &&
			    !(all[j].img = mkd_image_load(fls.v[j]))) {
				errf(e, c, "decode");
				goto out_err;
			}
			if (repaint(&og, all[j].img, &rf,
			            mt ? &all[j].bd : NULL, 1, &nx, e, c) != 0)
				goto out_err;
		}
		mkd_icon_bytes_free(&og);
		if (!stage_made) {
			jpath(rd, sizeof(rd), out, "replacement");
			mkdir_p(rd);
			chmod(out, 0700);
			stage_made = 1;
		}
		mkd_sha256_bytes(nx.data, nx.len, aft);
		jpath(sp, sizeof(sp), rd, nm);
		if (mkd_icon_write(sp, nx.data, nx.len, aft, e, c) != 0 ||
		    recs_put(ls, nm, sum, aft, e, c) != 0)
			goto out_err;
		mkd_icon_bytes_free(&nx);
	}
	if (save_stage(out, ls, e, c) != 0)
		goto out_err;
	if (verbose)
		printf("Prepared %zu cache images for %s (%s)\n", ls->n,
		       in->tgt, in->mode);
	rc = 0;
out_err:
	if (rc != 0 && stage_made)
		mkd_remove_tree(out, 0);
	mkd_icon_bytes_free(&nx);
	mkd_icon_bytes_free(&og);
	for (i = 0; all && i < fls.n; i++)
		if (all[i].img)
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
	struct vec nms = { 0 };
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
	rc = write_plan(out, &in, &nms, &ls, !batch, e, esz);
done:
	recs_free(&ls);
	vfree(&nms);
	return rc;
}

static void
forget_stage(const char *d, const struct vec *drop)
{
	struct recs rs = { 0 };
	char p[PATH_MAX];
	size_t i;

	read_recs(d, &rs, NULL, 0);
	for (i = 0; i < drop->n; i++)
		if (!rep_path(p, d, drop->v[i]))
			unlink(p);
	write_manifest(d, &rs, drop, NULL, 0);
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
	int fd, pfd = -1, sfd = -1, pr, fr, ok, has_tmp = 0;

	b->cnt[i] = 0;
	if (require_store_root(st_dir, e, c) < 0)
		return -1;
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
		fr = !idx_get(&b->claimed, nm, 0);
		if (fr)
			(void)idx_get(&b->claimed, nm, 1);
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
		if ((pfd = open(p, O_RDONLY | O_NOFOLLOW | O_NONBLOCK |
		                           O_CLOEXEC)) < 0) {
			errf(e, c, "open %s", p);
			goto ef;
		}
		if (fstat(pfd, &st) || !S_ISREG(st.st_mode) ||
		    st.st_size < 0 || (uint64_t)st.st_size > (32u << 20)) {
			errf(e, c, "bad size: %s", p);
			goto ef;
		}
		snprintf(tmpnm, sizeof(tmpnm), ".mkd-%d-%08x%08x.tmp",
		         (int)getpid(), arc4random(), arc4random());
		jpath(q, sizeof(q), st_dir, tmpnm);
		if (!fclonefileat(pfd, sfd, tmpnm, CLONE_NOOWNERCOPY)) {
			close(pfd);
			pfd = -1;
			has_tmp = 1;
			if (fchownat(sfd, tmpnm, own.st_uid, own.st_gid,
			             AT_SYMLINK_NOFOLLOW) ||
			    fchmodat(sfd, tmpnm, 0644, AT_SYMLINK_NOFOLLOW)) {
				errf(e, c, "chmod %s", nm);
				goto ef;
			}
			if ((fd = openat(sfd, tmpnm,
			                 O_RDONLY | O_NOFOLLOW | O_CLOEXEC)) <
			    0) {
				errf(e, c, "open %s", nm);
				goto ef;
			}
			ok = !mkd_icon_read_fd(fd, p, &by, e, c);
			close(fd);
			if (!ok)
				goto ef;
			mkd_sha256_bytes(by.data, by.len, sum);
			ok = !strcmp(sum, r->aft) &&
			     mkd_icon_bitmap_read(by.data, by.len, &h);
			mkd_icon_bytes_free(&by);
			if (!ok) {
				errf(e, c, "bad staged file: %s", nm);
				goto ef;
			}
			if (!mkd_icon_has_xattr(q, r->aft) &&
			    setxattr(q, MKD_ICON_XATTR, r->aft, 64, 0,
			             XATTR_NOFOLLOW)) {
				errf(e, c, "xattr %s", nm);
				goto ef;
			}
		} else {
			ok = !mkd_icon_read_fd(pfd, p, &by, e, c);
			close(pfd);
			pfd = -1;
			if (!ok)
				goto ef;
			mkd_sha256_bytes(by.data, by.len, sum);
			if (strcmp(sum, r->aft) != 0 ||
			    !mkd_icon_bitmap_read(by.data, by.len, &h)) {
				errf(e, c, "bad staged file: %s", nm);
				goto ef;
			}
			if ((fd = openat(sfd, tmpnm, OEXCL, 0644)) < 0) {
				errf(e, c, "open %s", nm);
				goto ef;
			}
			has_tmp = 1;
			ok = !mkd_write_all(fd, by.data, by.len) &&
			     !fsetxattr(fd, MKD_ICON_XATTR, r->aft, 64, 0,
			                0) &&
			     !fchown(fd, own.st_uid, own.st_gid) &&
			     !fchmod(fd, 0644);
			ok = !close(fd) && ok;
			mkd_icon_bytes_free(&by);
			if (!ok) {
				errf(e, c, "write %s", nm);
				goto ef;
			}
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
	if (pfd >= 0)
		close(pfd);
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

	if (!mkd_icon_valid_name(nm))
		return errf(err, cap, "bad name: %s", nm ? nm : "");
	if (fstatat(sfd, nm, &sb, AT_SYMLINK_NOFOLLOW))
		return errno == ENOENT ? 0 :
		                         errf(err, cap, "stat %s: %s", nm,
		                              strerror(errno));
	if (!S_ISREG(sb.st_mode))
		return errf(err, cap, "not a regular file: %s", nm);
	if (jpath_err(p, sizeof(p), dir_path, nm, err, cap) < 0)
		return -1;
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

	require_store_root(st_dir, NULL, 0);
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

struct any_themed_ctx {
	const char *st_dir;
	int found;
};

static int
any_themed_cb(const char *dig, const char *bm, void *ctx)
{
	struct any_themed_ctx *a = ctx;
	char p2[PATH_MAX];

	(void)dig;
	jpath(p2, sizeof(p2), a->st_dir, bm);
	if (mkd_icon_has_xattr(p2, 0)) {
		a->found = 1;
		return 1;
	}
	return 0;
}

static int
any_themed(const char *st_dir)
{
	struct any_themed_ctx a = { st_dir, 0 };

	cache_desc_walk(any_themed_cb, &a);
	return a.found;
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
	char p[PATH_MAX], p2[PATH_MAX];
	struct vec nms = { 0 }, *lv;
	struct bctx bc = { argv, NULL, NULL, { 0 } };
	struct cidx idx;
	struct stat sb;
	size_t i, j, rm = 0, nd = 0, dc = 0, tot, th;
	int k, n, dfd, fr;
	id ic;

	if (!strcmp(cmd, "apply") && argc >= 3) {
		n = argc - 2;
		bc.cnt = ecalloc((size_t)n, sizeof(size_t));
		run_batch(&bc, n, !is_app);
		for (k = 0; k < n; k++)
			printf("Replaced %zu cache bitmaps.\n", bc.cnt[k]);
		free(bc.cnt);
		idx_rw(&bc.claimed, 1);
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
	} else if (!strcmp(cmd, "reset-themed") && argc == 2) {
		reset_themed();
	} else if (!strcmp(cmd, "reset-list") && argc >= 3) {
		idx_rw(&idx, 0);
		for (k = 2; k < argc; k++) {
			void *ipl = objc_autoreleasePoolPush();
			tg = norm_tgt(argv[k], is_app, p, sizeof(p));
			if ((ic = target_icon(tg, 0, NULL, 0))) {
				lv = idx_get(&idx,
				             desc_text(MID(ic, "digest")), 0);
				for (i = 0; lv && i < lv->n; i++)
					vpush(&nms, lv->v[i]);
				MV(ic, "release");
			}
			objc_autoreleasePoolPop(ipl);
		}
		idx_rw(&idx, 1);
		if (nms.n > 1)
			qsort(nms.v, nms.n, sizeof(*nms.v), mkd_name_cmp);
		for (i = 0; i < nms.n; i++) {
			if ((i && !strcmp(nms.v[i], nms.v[i - 1])) ||
			    !mkd_icon_valid_name(nms.v[i]))
				continue;
			jpath(p2, sizeof(p2), st_dir, nms.v[i]);
			if (!lstat(p2, &sb) && S_ISREG(sb.st_mode) &&
			    mkd_icon_has_xattr(p2, 0))
				printf("%s\n", nms.v[i]);
		}
	} else if (!strcmp(cmd, "reset-delete") && argc >= 3) {
		for (k = 2; k < argc; k++)
			mkd_vec_add_unique(&nms, argv[k]);
		require_store_root(st_dir, NULL, 0);
		if ((dfd = open(st_dir, O_DIRECTORY | O_CLOEXEC)) < 0)
			die("open store");
		for (i = 0; i < nms.n; i++) {
			fr = unlink_tagged_entry(dfd, st_dir, nms.v[i], NULL,
			                         0);
			rm += (size_t)(fr > 0);
		}
		close(dfd);
		printf("Deleted %zu cache bitmaps.\n", rm);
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
		die("usage: %s prepare|prepare-batch|apply|forget|status|"
		    "reset-themed|reset-list|reset-delete|any-themed ...",
		    argv0);
	}
	vfree(&nms);
	objc_autoreleasePoolPop(pl);
	return 0;
}
