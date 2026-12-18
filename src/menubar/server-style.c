/* WindowServer native menu-bar theming (LiveActivitiesQFA + Solarium).
 * Pure C99 + objc_msgSend (OBJC_FREE); no CG/SLS client display APIs.
 */
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <objc/message.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdio.h>
#include <string.h>
#include "../dock/frame.h"
#include "../inject/calls.h"
#include "../objc.h"
#include "arm64-match.h"
#include "code-page.h"
#include "server-sky.h"
#include "server-style.h"

#define F MKD_A64_EXACT
#define B MKD_A64_BRANCH
#define C MKD_A64_CBZ
#define A MKD_A64_ADRP
#define L MKD_A64_LDR64
#define T MKD_A64_TBZ
#define SFN(p)                                                         \
        ((p) ? ptrauth_sign_unauthenticated(                           \
                       (void *)(p), ptrauth_key_function_pointer, 0) : \
               0)
#define ACT() ((__atomic_load_n(&sstate, __ATOMIC_ACQUIRE) & 1) != 0)
#define FAIL(e, m) ((e) ? (*(e) = (m)) : 0, 0)
#define ISB(o) ((o) && CFGetTypeID((CFTypeRef)(o)) == CFBooleanGetTypeID())
#define SETR(o, s, y, v) \
        (mkd_responds((o), s) ? MV1((o), s, y, (v)) : (void)0)
#define C8(x) ((unsigned)lround((x) * 255))
#define CALL(i, T) ((T)SFN(S.hc[i]))
static char lstate_key, lcache_key;
#define LKEY ((const void *)&lstate_key)
#define CKEY ((const void *)&lcache_key)

static Class cls_layer, cls_backdrop, cls_filter, cls_array;
static dispatch_once_t cls_once;

static void
init_classes(void *ctx)
{
	(void)ctx;
	cls_layer = objc_getClass("CALayer");
	cls_backdrop = objc_getClass("CABackdropLayer");
	cls_filter = objc_getClass("CAFilter");
	cls_array = objc_getClass("NSArray");
}

typedef uint8_t U8;
typedef uint32_t U32;
typedef const uint32_t CU32;
typedef void (*UpdFn)(void *, void *, U32, void *, U8, U8, U8, U8, U8, U8,
                      const CGRect *, const CGRect *);
typedef void (*RshFn)(void *, CGRect, float, U32, U8, double, void *);
typedef void (*PktFn)(void *, U8);
typedef void (*UndFn)(void *, const void *);
typedef int (*DrkFn)(void *, CGRect);
struct ctx_ref {
	id root, l[5]; /* bx, bf, cap, pills, aux_cont */
	void *sp, *ow;
};
struct lsaved {
	uint8_t hid, has_op;
	float op;
};
struct lcache {
	double val[4];
	int has;
};
/* [0]=LiveActivitiesQFA (MenuBarQFA=true), [1]=Solarium offsets. */
static const size_t LAY[2][7] = {
	{ 0x60, 0x40, 0x48, 0x50, 0x78, 0xa8, 0xf8 },
	{ 0x98, 0x70, 0x78, 0x80, 0xb0, 0xe0, 0x150 },
};
static CU32 PAT[103] = {
	0xaa1503e2, 0xaa1403e3, 0x94000000, 0xaa0003f4, 0xf9407e68, 0xb4000068,
	0xf9402d15, 0x14000002, 0xf9403280, 0x4eac1d80, 0x4eab1d61, 0x4ea91d22,
	0x4eaa1d43, 0x94000000, 0xf9403680, 0x4eac1d80, 0x4eab1d61, 0x4ea91d22,
	0x4eaa1d43, 0x94000000, 0xf9407c08, 0xb4000008, 0xf9402d15, 0xb4000015,
	0xaa0103f4, 0xaa0003f3, 0xf9400010, 0xaa0003f1, 0xf2ea8151, 0xdac11a30,
	0xf8470e08, 0xf2f9f130, 0xd73f0910, 0xb4000000, 0x39444268, 0x37080008,
	0xf940aa68, 0xb4000008, 0xf9402d15, 0x14000000, 0xd2800015, 0x3941e3e8,
	0x6d0423e9, 0xa9055ff8, 0xa90657f6, 0xa9074ff4, 0xa9087bfd, 0x910203fd,
	0xaa0303f3, 0x6d0b23e9, 0xa90c5ff8, 0xa90d57f6, 0xa90e4ff4, 0xa90f7bfd,
	0x9103c3fd, 0x90000008, 0xf9400108, 0xf9400108, 0xf81983a8, 0xf940a808,
	0xa9047bfd, 0x910103fd, 0xaa0103f4, 0xaa0003f3, 0x90000008, 0xf9400108,
	0xf9400108, 0xf9000fe8, 0xb9400000, 0x6d082beb, 0x6d0923e9, 0xa90a57f6,
	0xa90b4ff4, 0xa90c7bfd, 0x910303fd, 0x4ea31c68, 0xa9035ff8, 0xa90457f6,
	0xa9054ff4, 0xa9067bfd, 0x910183fd, 0xd10683ff, 0x90000008, 0x121f1908,
	0x390fb268, 0xd2800000, 0xaa1303e1, 0xa9417bfd, 0xa8c24ff4, 0xd503237f,
	0xa9bd57f6, 0xa9014ff4, 0xa9027bfd, 0x910083fd, 0xb4000000, 0xaa0003f5,
	0xf9402c13, 0xb4000013, 0x94000000, 0xaa0003f4, 0xf94066b5, 0xb4000015,
	0xf94002b0
};
static CU32 MSK[103] = { F, F, B, F, F, C, F, F, F, F, F, F, F, B, F, F, F, F,
                         F, B, F, C, F, C, F, F, F, F, F, F, F, F, F, C, F, T,
                         F, C, F, B, F, F, F, F, F, F, F, F, F, F, F, F, F, F,
                         F, A, L, F, F, F, F, F, F, F, A, L, F, F, F, F, F, F,
                         F, F, F, F, F, F, F, F, F, F, A, F, F, F, F, F, F, F,
                         F, F, F, F, C, F, F, C, B, F, F, C, F };
static const uint8_t SPEC[11][3] = {
	{ 0, 8, 88 }, { 8, 12, 37 }, { 20, 16, 14 }, { 36, 6, 92 },
	{ 42, 7, 4 }, { 49, 11, 4 }, { 60, 9, 4 },   { 69, 7, 4 },
	{ 76, 7, 4 }, { 83, 6, 10 }, { 89, 14, 0 },
};
static CU32 ORIG[8][4] = {
	{ 0xd503237f, 0xd10683ff, 0x6d1423e9, 0xa91567fa },
	{ 0xd503237f, 0xd10203ff, 0x6d0233ed, 0x6d032beb },
	{ 0xd503237f, 0xd10403ff, 0x6d0933ed, 0x6d0a2beb },
	{ 0xd503237f, 0xd10683ff, 0x6d1423e9, 0xa91567fa },
	{ 0xd503237f, 0xd10243ff, 0x6d0233ed, 0x6d032beb },
	{ 0xd503237f, 0xd10403ff, 0x6d0933ed, 0x6d0a2beb },
	{ 0xd503237f, 0xd10143ff, 0xa90257f6, 0xa9034ff4 },
	{ 0xd503237f, 0xd10343ff, 0x6d063bef, 0x6d0733ed },
};
/* Lock order: SkyLight locks (outer) -> slk (inner, layer/state only). */
static pthread_mutex_t slk = PTHREAD_MUTEX_INITIALIZER;
static struct mkd_style_cfg scfg;
static int sstate; /* bit 0 = active, bit 1 = dark (mutated under slk) */
static struct {
	char dir[512], side[8];
	struct mkd_frame_assets *fa;
	int failed;
	struct {
		double w, h, sc;
		CGImageRef img;
	} cache[4];
	size_t next;
} theme;

static void
theme_cache_clear(void)
{
	size_t i;
	if (theme.fa) {
		mkd_frame_assets_close(theme.fa);
		theme.fa = NULL;
	}
	for (i = 0; i < 4; i++) {
		if (theme.cache[i].img) {
			CGImageRelease(theme.cache[i].img);
			theme.cache[i].img = NULL;
		}
		theme.cache[i].w = theme.cache[i].h = theme.cache[i].sc = 0;
	}
	theme.dir[0] = theme.side[0] = '\0';
	theme.failed = 0;
	theme.next = 0;
}

/* Render the Plasma theme panel-background for a docked top menubar:
 * north prefix (or unprefixed fallback) with ONLY MKD_BORDER_BOTTOM so
 * the themed outline appears strictly along the wallpaper-facing edge. */
static CGImageRef
theme_frame_image(const struct mkd_style_cfg *c, double w, double h,
                  double sc)
{
	char err[256];
	size_t i;
	CGImageRef img;
	if (!c || !c->assets[0] || w <= 0 || h <= 0 || sc <= 0)
		return NULL;
	if (strcmp(theme.dir, c->assets) != 0)
		theme_cache_clear();
	if (!theme.fa) {
		if (theme.failed)
			return NULL;
		snprintf(theme.dir, sizeof(theme.dir), "%s", c->assets);
		if ((theme.fa = mkd_frame_assets_open_side(c->assets, "north",
		                                            err, sizeof(err))))
			snprintf(theme.side, sizeof(theme.side), "north");
		else if ((theme.fa = mkd_frame_assets_open_side(
				  c->assets, "south", err, sizeof(err))))
			snprintf(theme.side, sizeof(theme.side), "south");
		else {
			theme.failed = 1;
			return NULL;
		}
	}
	for (i = 0; i < 4; i++)
		if (theme.cache[i].img && fabs(theme.cache[i].w - w) < 0.5 &&
		    fabs(theme.cache[i].h - h) < 0.5 &&
		    fabs(theme.cache[i].sc - sc) < 0.01)
			return theme.cache[i].img;
	img = mkd_frame_assets_render_borders(theme.fa, theme.side, w, h, sc,
	                                       MKD_BORDER_BOTTOM, err,
	                                       sizeof(err));
	if (!img)
		return NULL;
	i = theme.next++ % 4;
	if (theme.cache[i].img)
		CGImageRelease(theme.cache[i].img);
	theme.cache[i].w = w;
	theme.cache[i].h = h;
	theme.cache[i].sc = sc;
	theme.cache[i].img = img;
	return img;
}
static struct {
	U32 *hs[8], ho[8][4]; /* QFA 0..2, Solarium 3..5, und 6, drk 7 */
	void *hc[8];
	void (*walk)(void (^)(void *)), (*reb)(void);
	void (*sreb)(void *, uint64_t), (*shd)(void *), (*opq)(void *);
	unsigned cnt[5]; /* upd, rsh, pkt, und, drk */
	int ok, tb;
} S;

static int
style_state(struct mkd_style_cfg *c, int st)
{
	int prev;
	pthread_mutex_lock(&slk);
	prev = __atomic_load_n(&sstate, __ATOMIC_ACQUIRE) & 1;
	if (st < 0)
		*c = scfg;
	else {
		theme_cache_clear();
		if (c)
			scfg = *c;
		__atomic_store_n(&sstate, st, __ATOMIC_RELEASE);
	}
	pthread_mutex_unlock(&slk);
	return prev;
}
static int
nv(id v, double *x)
{
	return mkd_kind(v, "NSNumber") && !ISB(v) &&
	       isfinite(*x = MD(v, "doubleValue"));
}
static void
mkd_style_defaults(struct mkd_style_cfg *c)
{
	memset(c, 0, sizeof(*c));
	c->bg[0] = 0.16;
	c->bg[1] = 0.18;
	c->bg[2] = 0.20;
	c->bg[3] = 1;
	c->border[0] = c->border[1] = c->border[2] = 1;
	c->border[3] = 0.12;
	c->border_width = c->opacity = -1;
	c->dark = 1;
}
double
mkd_style_effective_alpha(const struct mkd_style_cfg *c)
{
	double a = !c              ? 1 :
	           c->opacity >= 0 ? c->opacity :
	           c->has_bg_alpha ? c->bg[3] :
	           c->blur > 0     ? 0.85 :
	                             1;
	return a < 0 ? 0 : (a > 1 ? 1 : a);
}
static int
parse_color(id val, double o[4], int *ha)
{
	const char *s, *hx = "0123456789abcdef", *p, *q;
	double v[4];
	size_t n, i, st;
	int s255 = 0;
	if (mkd_kind(val, "NSString") && (s = mkd_cstr(val))) {
		if (!strcmp(s, "none") || !strcmp(s, "transparent"))
			return memset(o, 0, 32), ha ? (*ha = 1) : 1, 1;
		if (s[0] != '#' ||
		    ((n = strlen(s + 1)) != 3 && n != 6 && n != 8))
			return 0;
		for (st = n == 3 ? 1 : 2, i = 0; i < (n == 3 ? 3 : n / 2);
		     i++) {
			p = strchr(hx, (unsigned char)s[1 + i * st] | 32);
			q = n == 3 ? p :
			             strchr(hx,
			                    (unsigned char)s[2 + i * 2] | 32);
			if (!p || !q || !*p || !*q)
				return 0;
			o[i] = (double)(((p - hx) << 4) | (q - hx)) / 255.0;
		}
		return o[3] = n == 8 ? o[3] : 1, ha ? (*ha = n == 8) : 0, 1;
	}
	if (!mkd_kind(val, "NSArray") ||
	    ((n = mkd_count(val)) != 3 && n != 4))
		return 0;
	for (i = 0; i < n; i++) {
		if (!nv(mkd_at(val, i), &v[i]) || v[i] < 0 || v[i] > 255)
			return 0;
		s255 |= i < 3 && v[i] > 1.0;
	}
	for (i = 0; i < n; i++)
		o[i] = (i < 3 ? s255 : v[3] > 1.0) ? v[i] / 255.0 : v[i];
	o[3] = n == 4 ? o[3] : 1.0;
	return o[0] <= 1 && o[1] <= 1 && o[2] <= 1 && o[3] <= 1 &&
	       (ha ? (*ha = n == 4) : 0, 1);
}
int
mkd_style_parse_json(const char *json, struct mkd_style_cfg *out,
                      const char **err)
{
	static const struct {
		const char *a, *b;
		uint8_t off, lo, hi;
	} K[8] = {
		{ "bg", "background", offsetof(struct mkd_style_cfg, bg), 0,
		  0 },
		{ "border", "", offsetof(struct mkd_style_cfg, border), 0, 0 },
		{ "borderWidth", "border_width",
		  offsetof(struct mkd_style_cfg, border_width), 0, 8 },
		{ "height", "", offsetof(struct mkd_style_cfg, height), 20,
		  64 },
		{ "radius", "", offsetof(struct mkd_style_cfg, radius), 0,
		  32 },
		{ "opacity", "", offsetof(struct mkd_style_cfg, opacity), 0,
		  1 },
		{ "blur", "", offsetof(struct mkd_style_cfg, blur), 0, 100 },
		{ "dark", "", 0, 0, 1 },
	};
	struct mkd_style_cfg c;
	const char *p, *e = NULL;
	void *pool;
	id d, v;
	double x;
	size_t i;
	if (!json || !out)
		return FAIL(err, "style-set requires a JSON object");
	for (p = json; *p; p++)
		if ((unsigned char)*p < 0x20u && *p != '\t')
			return FAIL(err, "style-set JSON control char");
	if ((size_t)(p - json) >= 900u)
		return FAIL(err, "style-set JSON exceeds 900 bytes");
	pool = objc_autoreleasePoolPush();
	d = mkd_json_decode(MSG2(id, CLS("NSData"),
	                         "dataWithBytes:length:", const void *, json,
	                         unsigned long, (unsigned long)(p - json)),
	                    0);
	mkd_style_defaults(&c);
	if (!mkd_kind(d, "NSDictionary"))
		e = "style-set invalid JSON object";
	for (i = 0; !e && i < 8; i++) {
		if (!(v = mkd_get_string(d, K[i].a)) &&
		    (!*K[i].b || !(v = mkd_get_string(d, K[i].b))))
			continue;
		if (i < 2) {
			if (!parse_color(v, (double *)((char *)&c + K[i].off),
			                 i == 0 ? &c.has_bg_alpha : NULL))
				e = "style-set invalid color";
			else if (i == 1)
				c.has_border = 1;
		} else if (i >= 6 && ISB(v))
			x = CFBooleanGetValue((CFBooleanRef)v) != 0,
			i == 6 ? (c.blur = x ? 15 : 0) :
				 (c.dark = (int)x, c.dark_explicit = 1);
		else if (!nv(v, &x) ||
		         (i == 7 ? (x != 0 && x != 1) :
		                   (x != 0 && (x < K[i].lo || x > K[i].hi))))
			e = "style-set value out of range";
		else if (i == 7) {
			c.dark = (int)x;
			c.dark_explicit = 1;
		} else
			memcpy((char *)&c + K[i].off, &x, sizeof(x));
	}
	if (!e && (v = mkd_get_string(d, "assets"))) {
		const char *ap =
			mkd_kind(v, "NSString") ? mkd_utf8(v) : NULL;
		if (!ap || *ap != '/' || strstr(ap, "..") ||
		    strlen(ap) >= sizeof(c.assets))
			e = "style-set invalid assets path";
		else
			snprintf(c.assets, sizeof(c.assets), "%s", ap);
	}
	objc_autoreleasePoolPop(pool);
	if (e)
		return FAIL(err, e);
	if (!c.dark_explicit)
		c.dark = (0.2126 * c.bg[0] + 0.7152 * c.bg[1] +
		          0.0722 * c.bg[2]) < 0.5;
	if (!c.has_border && !c.dark) {
		c.border[0] = c.border[1] = c.border[2] = 0;
		c.border[3] = 0.12;
	}
	*out = c;
	return 1;
}

/* Matches WSCAContextScopeTransaction commit protocol for local CAContext. */
static void
ws_tx(int commit, void *ctx)
{
	id tx = CLS("CATransaction"), ca = NULL;
	CFArrayRef a;
	if (!commit) {
		mkd_tx_begin();
		return SETR(tx, "setDisableSignPosts:", BOOL, YES);
	}
	if (ctx && (memcpy(&ca, (const char *)ctx + 0x10, sizeof(ca)), ca) &&
	    mkd_responds(tx, "setCommittingContexts:") &&
	    (a = CFArrayCreate(NULL, (const void **)&ca, 1,
	                       &kCFTypeArrayCallBacks))) {
		MV1(tx, "setCommittingContexts:", id, (id)a);
		CFRelease(a);
	}
	mkd_tx_commit();
}
static id
l_op(id p, const char *tag, Class cl, int at0, CGRect f, double sc,
     const double *rgb, double a)
{
	char nm[32];
	id ss, list, sub;
	unsigned long i, n;
	const char *s;
	CGColorRef col;
	snprintf(nm, sizeof(nm), "makde.menubar.%s", tag);
	ss = p ? MID(p, "sublayers") : NULL, n = mkd_count(ss);
	list = !cl && n ? MID(ss, "copy") : ss;
	for (i = 0; i < n; i++)
		if ((sub = mkd_at(list, i)) &&
		    (s = mkd_cstr(MID(sub, "name"))) && !strcmp(s, nm)) {
			if (cl)
				goto cfg;
			MV(sub, "removeFromSuperlayer");
		}
	if (!cl)
		return n ? mkd_rel(list) : (void)0, (id)NULL;
	if (!p || !(sub = MID((id)cl, "layer")))
		return NULL;
	MV1(sub, "setName:", id, STR(nm));
	MV1(sub, "setActions:", id, mkd_no_layer_actions());
	MV1(sub, "setAutoresizingMask:", unsigned, 0x12u);
	at0 ? MSG2(void, p, "insertSublayer:atIndex:", id, sub, unsigned, 0u) :
	      MV1(p, "addSublayer:", id, sub);
cfg:
	MV1(sub, "setFrame:", CGRect, f);
	MV1(sub, "setContentsScale:", double, sc);
	if (rgb) {
		struct lcache *lc = mkd_assoc_pod(sub, CKEY, sizeof(*lc), 1);
		if (!lc || !lc->has || lc->val[0] != rgb[0] ||
		    lc->val[1] != rgb[1] || lc->val[2] != rgb[2] ||
		    lc->val[3] != a) {
			col = CGColorCreateSRGB(rgb[0], rgb[1], rgb[2], a);
			MV1(sub, "setBackgroundColor:", CGColorRef, col);
			CGColorRelease(col);
			if (lc) {
				lc->val[0] = rgb[0];
				lc->val[1] = rgb[1];
				lc->val[2] = rgb[2];
				lc->val[3] = a;
				lc->has = 1;
			}
		}
	}
	MV1(sub, "setHidden:", BOOL, NO);
	return sub;
}
static void
layer_state(id l, int hide, int zop)
{
	const void *k = LKEY;
	struct lsaved *st;
	int h = 1;
	float op = 0;
	if (!l)
		return;
	if (hide) {
		if (!mkd_assoc(l, k) &&
		    (st = mkd_assoc_pod(l, k, sizeof(*st), 1)))
			st->hid = MB(l, "isHidden") != 0,
			st->has_op = zop != 0,
			st->op = zop ? MSG(float, l, "opacity") : 0;
	} else if ((st = mkd_assoc_pod(l, k, sizeof(*st), 0))) {
		h = st->hid;
		zop = st->has_op;
		op = st->op;
		mkd_setassoc(l, k, nil);
	} else
		return;
	MV1(l, "setHidden:", BOOL, h != 0);
	if (zop)
		MV1(l, "setOpacity:", float, op);
}
static void
style_layers(const struct ctx_ref *r, const struct mkd_style_cfg *c)
{
	id bg, bl, flt;
	CGRect rb, fr, in;
	double sc = 1.0, bw, h;
	float rsc = 0;
	BOOL flp;
	int i;
	dispatch_once_f(&cls_once, NULL, init_classes);
	if (r->ow)
		memcpy(&rsc, (const char *)r->ow + 0x220, sizeof(rsc)),
			sc = rsc >= 1.5f ? 2.0 : 1.0;
	for (i = 0; i < 5; i++)
		layer_state(r->l[i], 1, i == 2);
	rb = mkd_bounds(r->root);
	flp = MB(r->root, "isGeometryFlipped");
	h = c->height > 0 ? c->height : rb.size.height;
	fr = CGRectMake(0, !flp && rb.size.height > h ? rb.size.height - h : 0,
	                rb.size.width, h);
	in = CGRectMake(0, 0, fr.size.width, fr.size.height);
	if (!(bg = l_op(r->root, "style", cls_layer, 1, fr, sc, NULL, 0)))
		return;
	MV1(bg, "setCornerRadius:", double, c->radius);
	MV1(bg, "setMasksToBounds:", BOOL, c->radius > 0);
	MV1(bg, "setBackgroundColor:", CGColorRef, NULL);
	MV1(bg, "setOpacity:", float, 1);
	if (c->blur > 0 && cls_backdrop && cls_filter &&
	    (bl = l_op(bg, "blur", cls_backdrop, 1, in, sc, NULL, 0))) {
		struct lcache *lc = mkd_assoc_pod(bl, CKEY, sizeof(*lc), 1);
		if (!lc || !lc->has || lc->val[0] != c->blur ||
		    !mkd_count(MID(bl, "filters"))) {
			flt = MSG1(id, (id)cls_filter, "filterWithType:", id,
			           STR("gaussianBlur"));
			if (!flt) {
				l_op(bg, "blur", Nil, 0, CGRectZero, 0, NULL,
				     0);
			} else {
				SETR(bl, "setWindowServerAware:", BOOL, YES);
				SETR(bl, "setScale:", double, 1.0);
				SETR(bl, "setMarginWidth:", double, 0.0);
				SETR(bl, "setEnabled:", BOOL, YES);
				MV2(flt, "setValue:forKey:", id,
				    mkd_number(c->blur), id,
				    STR("inputRadius"));
				MV2(flt, "setValue:forKey:", id,
				    mkd_boolean(1), id,
				    STR("inputNormalizeEdges"));
				MV1(flt, "setName:", id,
				    STR("makde.panel.kawase"));
				MV1(bl, "setFilters:", id,
				    MSG1(id, (id)cls_array,
				         "arrayWithObject:", id, flt));
				if (lc) {
					lc->val[0] = c->blur;
					lc->has = 1;
				}
			}
		}
	} else
		l_op(bg, "blur", Nil, 0, CGRectZero, 0, NULL, 0);
	{
		CGImageRef timg = theme_frame_image(c, in.size.width,
		                                    in.size.height, sc);
		id fill;
		if (timg) {
			if ((fill = l_op(bg, "fill", cls_layer, 0, in, sc,
			                 NULL, 1.0))) {
				struct lcache *lc = mkd_assoc_pod(
					fill, CKEY, sizeof(*lc), 0);
				if (lc)
					lc->has = 0;
				MV1(fill, "setBackgroundColor:", CGColorRef,
				    NULL);
				MV1(fill, "setContents:", CGImageRef, timg);
				MV1(fill, "setOpacity:", float, 1.0f);
			}
			l_op(bg, "border", Nil, 0, CGRectZero, 0, NULL, 0);
		} else {
			if ((fill = l_op(bg, "fill", cls_layer, 0, in, sc,
			                 c->bg, mkd_style_effective_alpha(c))))
				MV1(fill, "setContents:", CGImageRef, NULL);
			bw = c->border_width < 0 ? 1.0 / sc : c->border_width;
			fr = CGRectMake(0, flp ? in.size.height - bw : 0,
			                in.size.width, bw);
			l_op(bg, "border",
			     c->border[3] > 0 && bw > 0 && in.size.height > 0 ?
			             cls_layer :
			             Nil,
			     0, fr, sc, c->border, c->border[3]);
		}
	}
}
/* mode: 0 = restore, 1 = apply, 2 = pocket-hide; returns 1 if handled. */
static int
style_ctx_sync(void *ctx, int k, int mode, int cidx)
{
	const size_t *o = LAY[k != 0];
	struct ctx_ref r;
	void *p, *aux = NULL, *sp = NULL, *ow = NULL;
	int act = 1, i;
	if (k < 0 || (!ctx && mode != 2) || (mode && !ACT()))
		return 0;
	pthread_mutex_lock(&slk);
	if (mode && !(act = ACT()))
		goto out;
	if (cidx >= 0)
		__atomic_add_fetch(&S.cnt[cidx], 1u, __ATOMIC_RELAXED);
	if (!ctx)
		goto out;
	p = objc_autoreleasePoolPush();
	memset(&r, 0, sizeof(r));
	memcpy(&r.root, (const char *)ctx + o[0], sizeof(r.root));
	for (i = 0; i < 4; i++)
		memcpy(&r.l[i], (const char *)ctx + o[1 + i], sizeof(r.l[i]));
	if ((memcpy(&aux, (const char *)ctx + o[5], sizeof(aux)), aux))
		memcpy(&r.l[4], (const char *)aux + 0, sizeof(r.l[4]));
	if ((memcpy(&r.sp, (const char *)ctx + o[6], sizeof(r.sp)), r.sp))
		memcpy(&r.ow, (const char *)r.sp + 0x58, sizeof(r.ow));
	if (mode == 2 ? r.l[2] != NULL : (!mode || r.root != NULL)) {
		ws_tx(0, NULL);
		if (mode == 1)
			style_layers(&r, &scfg);
		else if (mode == 2)
			layer_state(r.l[2], 1, 1);
		else
			for (l_op(r.root, "style", Nil, 0, CGRectZero, 0, NULL,
			          0),
			     i = 0;
			     i < 5; i++)
				layer_state(r.l[i], 0, 0);
		ws_tx(1, ctx);
	}
	if (mode == 2 || !mode || r.root)
		sp = mode == 2 ? NULL : r.sp, ow = mode ? r.ow : NULL;
	objc_autoreleasePoolPop(p);
out:
	pthread_mutex_unlock(&slk);
	if (sp && S.opq)
		S.opq(sp);
	if (ow && S.shd && ACT())
		S.shd(ow);
	return act;
}

#define DEF_HK(K)                                                             \
        static void hk_upd##K(void *a, void *b, U32 c, void *d, U8 e, U8 f,   \
                              U8 g, U8 h, U8 i, U8 j, const CGRect *x,        \
                              const CGRect *y)                                \
        {                                                                     \
                dispatch_group_enter(mkd_calls()),                           \
                        CALL((K) * 3, UpdFn)(a, b, c, d, e, f, g, h, i, j, x, \
                                             y),                              \
                        (void)style_ctx_sync(a, (K), 1, 0),                   \
                        dispatch_group_leave(mkd_calls());                   \
        }                                                                     \
        static void hk_rsh##K(void *a, CGRect b, float c, U32 d, U8 e,        \
                              double f, void *g)                              \
        {                                                                     \
                dispatch_group_enter(mkd_calls()),                           \
                        CALL((K) * 3 + 1, RshFn)(a, b, c, d, e, f, g),        \
                        (void)style_ctx_sync(a, (K), 1, 1),                   \
                        dispatch_group_leave(mkd_calls());                   \
        }                                                                     \
        static void hk_pkt##K(void *ctx, U8 show)                             \
        {                                                                     \
                dispatch_group_enter(mkd_calls());                           \
                if (!style_ctx_sync(ctx, (K), 2, 2))                          \
                        CALL((K) * 3 + 2, PktFn)(ctx, show);                  \
                dispatch_group_leave(mkd_calls());                           \
        }
DEF_HK(0)
DEF_HK(1)
static void
hk_und(void *self, const void *props)
{
	uint8_t cp[0x20];
	dispatch_group_enter(mkd_calls());
	if (ACT() && props)
		__atomic_add_fetch(&S.cnt[3], 1u, __ATOMIC_RELAXED),
			memcpy(cp, props, 0x20), cp[0x18] &= (uint8_t)~1u,
			props = cp;
	CALL(6, UndFn)(self, props), dispatch_group_leave(mkd_calls());
}
static int
hk_drk(void *disp, CGRect r)
{
	int st, res;
	dispatch_group_enter(mkd_calls()),
		st = __atomic_load_n(&sstate, __ATOMIC_ACQUIRE);
	res = (st & 1) ? (__atomic_add_fetch(&S.cnt[4], 1u, __ATOMIC_RELAXED),
	                  (st >> 1) & 1) :
	                 CALL(7, DrkFn)(disp, r);
	return dispatch_group_leave(mkd_calls()), res;
}
static const void *const HFN[8] = {
	(const void *)hk_upd0, (const void *)hk_rsh0, (const void *)hk_pkt0,
	(const void *)hk_upd1, (const void *)hk_rsh1, (const void *)hk_pkt1,
	(const void *)hk_und,  (const void *)hk_drk,
};

static int
owns(CU32 *site, const void *fn)
{
	U32 jw[4];
	return site && fn &&
	       (mkd_code_jump_words(jw, fn), !memcmp(site, jw, 16));
}
int
mkd_style_ctx_kind(void *ctx)
{
	void *rv = NULL, **vt, *s7 = NULL, *u;
	if (!ctx || (!S.hs[0] && !S.hs[3]) ||
	    (memcpy(&rv, (const char *)ctx + 0, sizeof(rv)), !rv))
		return -1;
	vt = (void **)ptrauth_auth_data(
		rv, ptrauth_key_process_independent_data,
		ptrauth_blend_discriminator(ctx, 0x540a));
	if (!vt)
		return -1;
	memcpy(&s7, (const char *)vt + 0x38, sizeof(s7));
	u = ptrauth_strip(s7, ptrauth_key_function_pointer);
	return S.hs[0] && u == (const void *)S.hs[0] ? 0 :
	       S.hs[3] && u == (const void *)S.hs[3] ? 1 :
	                                               -1;
}
static int
resolve_sites(int bind, const char **err)
{
	struct mkd_arm64_pat pats[11];
	CU32 *stxt = NULL, *hits[11], *m;
	U32 *f[11];
	void (*w)(void (^)(void *)), (*r)(void);
	size_t scnt = 0, i;

	if ((bind && S.ok) || !mkd_sky_text(&stxt, &scnt, err))
		return bind && S.ok;
	for (i = 0; i < 11; i++) {
		pats[i].words = PAT + SPEC[i][0];
		pats[i].masks = MSK + SPEC[i][0];
		pats[i].len = SPEC[i][1];
	}
	mkd_arm64_find_batch(stxt, scnt, pats, 11, hits);
	for (i = 0; i < 11; i++) {
		m = hits[i];
		if (!m || (size_t)(m - stxt) < SPEC[i][2])
			return FAIL(err, "SkyLight menubar pattern mismatch");
		m -= SPEC[i][2];
		if ((size_t)(m - stxt) + 4u > scnt ||
		    (i < 8 && memcmp(m, ORIG[i], 16) && !owns(m, HFN[i])))
			return FAIL(err, "SkyLight menubar prologue mismatch");
		f[i] = (U32 *)(uintptr_t)m;
	}
	if (!(w = mkd_sky_space_walk(err)) ||
	    !(r = mkd_sky_rebuild_entry(err)))
		return 0;
	if (!bind)
		return 1;
	for (i = 0; i < 8; i++) {
		S.hs[i] = f[i];
		memcpy(S.ho[i], ORIG[i], 16);
	}
	S.walk = w;
	S.reb = r;
	S.sreb = (void (*)(void *, uint64_t))SFN(f[8]);
	S.shd = (void (*)(void *))SFN(f[9]);
	S.opq = (void (*)(void *))SFN(f[10]);
	return S.ok = 1;
}
int
mkd_style_verify_skylight(const char **err)
{
	return resolve_sites(0, err);
}
static unsigned
count_hk(unsigned *tot)
{
	unsigned n = 0, t = 0, i;
	for (i = 0; S.ok && i < 8; i++)
		if (S.hs[i]) {
			t++;
			n += owns(S.hs[i], HFN[i]) != 0;
		}
	if (tot)
		*tot = t ? t : 5u;
	return n;
}
int
mkd_style_installed(void)
{
	return ACT() || count_hk(NULL) > 0;
}
static const char *
patch_all(int on)
{
	const char *first = NULL, *e;
	U32 jw[4];
	int i;
	for (mkd_server_patch_clear(), i = 0; S.ok && i < 8; i++) {
		if (!S.hs[i] || (owns(S.hs[i], HFN[i]) != 0) == on)
			continue;
		if (on)
			mkd_code_jump_words(jw, HFN[i]);
		mkd_server_patch(S.hs[i], on ? jw : S.ho[i], 4);
		if ((e = mkd_server_patch_error())) {
			if (on)
				return e;
			first = first ? first : e;
		}
		mkd_server_patch_clear();
	}
	return first;
}
/* Keep space/context access and sreb inside walk (no escaped space ptr);
 * invoke reb only after traversal completes.
 */
static unsigned
touch_spaces(int apply, int do_reb)
{
	__block unsigned touched = 0, marked = 0;
	if (!S.walk)
		return 0;
	S.walk(^(void *s) {
	  void *ctx = NULL;
	  int k;
	  if (!s)
		  return;
	  if ((memcpy(&ctx, (const char *)s + 0xc8, sizeof(ctx)),
	       k = mkd_style_ctx_kind(ctx)) >= 0)
		  touched++, apply >= 0 ?
				     (void)style_ctx_sync(ctx, k, apply, -1) :
				     (void)0;
	  if (do_reb && S.sreb)
		  S.sreb(s, 0x41u), marked++;
	});
	return do_reb && marked && S.reb ? (S.reb(), touched) : touched;
}
static void
report(FILE *out, unsigned ctxs)
{
	struct mkd_style_cfg c;
	char th[8] = "none";
	unsigned tot, h = count_hk(&tot);
	int act;
	if (!out)
		return;
	pthread_mutex_lock(&slk);
	act = __atomic_load_n(&sstate, __ATOMIC_ACQUIRE) & 1;
	c = scfg;
	if (theme.fa)
		snprintf(th, sizeof(th), "%s", theme.side);
	pthread_mutex_unlock(&slk);
	if (!act && h) {
		fprintf(out,
		        "ERROR: native menu-bar style inactive "
		        "with %u/%u hooks still installed.\n",
		        h, tot);
		return;
	}
	if (!act)
		fprintf(out, "PASS: native menu-bar style native (0/%u hooks",
		        tot);
	else {
		fprintf(out,
		        "PASS: native menu-bar style active (%u/%u hooks, "
		        "%u context(s), dark=%d, bg=#%02x%02x%02x "
		        "opacity=%.2f blur=%.1f radius=%.1f height=%.1f "
		        "theme=%s",
		        h, tot, ctxs, c.dark, C8(c.bg[0]), C8(c.bg[1]),
		        C8(c.bg[2]), mkd_style_effective_alpha(&c), c.blur,
		        c.radius, c.height, th);
	}
	fprintf(out,
	        "; updates=%u reshapes=%u pockets=%u underbellys=%u "
	        "dark_queries=%u).\n",
	        __atomic_load_n(&S.cnt[0], __ATOMIC_ACQUIRE),
	        __atomic_load_n(&S.cnt[1], __ATOMIC_ACQUIRE),
	        __atomic_load_n(&S.cnt[2], __ATOMIC_ACQUIRE),
	        __atomic_load_n(&S.cnt[3], __ATOMIC_ACQUIRE),
	        __atomic_load_n(&S.cnt[4], __ATOMIC_ACQUIRE));
}
static const char *
style_set(const char *json, FILE *out)
{
	struct mkd_style_cfg c;
	const char *err = NULL;
	int i;
	if (!mkd_style_parse_json(json, &c, &err) || !resolve_sites(1, &err))
		return err;
	for (i = 0; i < 8; i++)
		if (S.hs[i]) {
			if (!owns(S.hs[i], HFN[i]) &&
			    memcmp(S.hs[i], S.ho[i], 16))
				return "SkyLight hook prologue mismatch";
			if (!S.hc[i] &&
			    (err = mkd_code_continuation_err(
				     S.ho[i], (uintptr_t)(S.hs[i] + 4),
				     &S.hc[i], "SkyLight")))
				return err;
		}
	style_state(&c, 1 | ((c.dark != 0) << 1));
	if ((err = patch_all(1))) {
		style_state(NULL, 0);
		(void)patch_all(0);
		(void)touch_spaces(0, 1);
		return err;
	}
	report(out, touch_spaces(1, 1));
	return NULL;
}
static const char *
style_restore(FILE *out)
{
	const char *e;
	int was = style_state(NULL, 0);
	if (!was && !count_hk(NULL)) {
		report(out, 0);
		return NULL;
	}
	e = patch_all(0);
	(void)touch_spaces(0, 1);
	return e ? e : (report(out, 0), NULL);
}
int
mkd_style_retire(const char **err)
{
	const char *e = style_restore(NULL);
	return err ? (*err = e) : 0, e != NULL;
}
void
mkd_style_destroy(void)
{
	int i;

	if (S.tb) {
		mkd_style_test_bind(NULL);
		return;
	}
	(void)style_state(NULL, 0);
	for (i = 0; i < 8; i++)
		mkd_code_page_free(&S.hc[i]);
}
int
mkd_style_cmd(const char *cmd, FILE *out, const char **err)
{
	const char *e = NULL;
	if (err)
		*err = NULL;
	if (!cmd)
		return 0;
	if (!strncmp(cmd, "style-set ", 10))
		e = style_set(cmd + 10, out);
	else if (!strcmp(cmd, "style-set"))
		e = "style-set requires a JSON object";
	else if (!strcmp(cmd, "style-restore"))
		e = style_restore(out);
	else if (!strcmp(cmd, "style-status"))
		report(out, S.ok ? touch_spaces(-1, 0) : 0);
	else
		return 0;
	return err ? (*err = e) : 0, 1;
}
void
mkd_style_test_bind(const struct mkd_style_test_env *env)
{
	int i;
	pthread_mutex_lock(&slk);
	__atomic_store_n(&sstate, 0, __ATOMIC_RELEASE);
	for (i = 0; i < 8; i++)
		mkd_code_page_free(&S.hc[i]);
	memset(&S, 0, sizeof(S));
	if (env) {
		for (i = 0; i < 8; i++)
			if ((S.hs[i] = env->sites[i]))
				memcpy(S.ho[i], env->orig[i], 16);
		S.walk = env->walk;
		S.sreb = env->set_rebuild;
		S.reb = env->rebuild;
		S.shd = env->clear_shadow;
		S.opq = env->update_opaque;
		S.ok = S.tb = 1;
	}
	pthread_mutex_unlock(&slk);
}
void
mkd_style_test_reset(void)
{
	mkd_style_test_bind(NULL);
}
