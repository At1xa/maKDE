/* Plasma artwork inside the panel host's windows, below its applets. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>
#include "../dock/frame.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "panel-geometry.h"
#include "spaces.h"
#include "surface.h"
#include "panel-background.h"
#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define CLAMP01(v) ((v) < 0.0 ? 0.0 : (v) > 1.0 ? 1.0 : (v))
#define NOISE_DIM 64
#define G mak4_get
#define CNT mak4_count
#define AT mak4_at
#define K mak4_kind
#define SHL MAK4_PANEL_BG_SHADOW_LAYERS
#define WGET mak4_wassoc_get
#define WSET mak4_wassoc_set
#define SFRAME mak4_set_frame_if
#define R CGRectMake
#define AKEY(l, k) MSG1(id, (l), "animationForKey:", id, STR(k))
#define RANM(l, k) MV1((l), "removeAnimationForKey:", id, STR(k))
#define GETF(l, s) MSG(float, (l), (s))
#define GETD(l, s) MSG(CGFloat, (l), (s))
#define SID(o, s, v) MV1((o), (s), id, (v))
#define SBOOL(o, s, v) MV1((o), (s), BOOL, (v))
#define SFLT(o, s, v) MV1((o), (s), float, (v))
#define PM(x) mak4_panel_##x
#define PBG(x) mak4_panel_bg_##x
#define MKV(c, r) MSG1(id, MID(CLS(c), "alloc"), "initWithFrame:", CGRect, (r))
#define SHID(l, h)                                                            \
        (MB(l, "isHidden") != (BOOL)(h) ? SBOOL(l, "setHidden:", (BOOL)(h)) : \
                                          (void)0)
#define SSC(l, s)                                          \
        (GETD(l, "contentsScale") != (s) ?                 \
                 MV1(l, "setContentsScale:", CGFloat, s) : \
                 (void)0)
#define SCNT(l, i)                                       \
        (MID(l, "contents") != (id)(i) ?                 \
                 MV1(l, "setContents:", CGImageRef, i) : \
                 (void)0)
#define SBG(l, c)                                               \
        (MSG(CGColorRef, l, "backgroundColor") != (c) ?         \
                 MV1(l, "setBackgroundColor:", CGColorRef, c) : \
                 (void)0)
#define NSARR(p, n)                                                  \
        MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, p, \
             unsigned long, n)
#define DIE(m)                    \
        do {                      \
                err_msg = STR(m); \
                goto fail;        \
        } while (0)
extern id const kCAGravityResize, kCAAnimationDiscrete, kCAFilterNearest;
typedef struct mak4_panel_config PC;
typedef struct mak4_panel_insets PI;
typedef struct mak4_surface SF;
typedef struct mak4_space_target SPT;
typedef struct mak4_panel_assets PA;
typedef struct mak4_panel_shadow_assets ShA;
typedef struct mak4_frame_piece_rect FPR;
struct transform3d {
	CGFloat m[16];
};
struct panel_bg_slot {
	PC config;
	PI fixed;
	CGRect screen_frame, base_frame, current_panel_rect;
	CGFloat scale;
	unsigned current_borders;
	int floating, fullscreen, strength, endpoint_kind, noise_strength;
	int noise_want_cached, noise_masked, opaque_dirty;
	struct mak4_contrast contrast;
	double pose, noise_dx, noise_dy;
	PA *frame_assets, *opaque_assets;
	CGImageRef docked_mask, floating_mask;
	id artwork, effect, noise, noise_layer, noise_mask;
	id noise_rx, noise_ry, noise_tile;
	id frame_layer, opaque_layer, shadow_layers[SHL];
};
struct bg_data {
	id windows, regions;
	SPT *targets;
	size_t target_count, target_cap, base_frame_count, pose_count,
		pose_cap, slot_count;
	CGRect *base_frames;
	double *poses;
	struct panel_bg_slot *slots;
	ShA shadow_tiles;
	int have_shadow, theme_adaptive, have_theme;
	CGColorRef fallback_color;
	char *theme_assets;
};
typedef struct panel_bg_slot Slot;
typedef struct bg_data BG;
static BOOL bg_docked = NO;
static double bg_floatingness = 1.0;
static Class bg_class;
static ptrdiff_t bg_offset;
static char fx_gate_key, fx_noise_want_key, op_gen_key, fx_key, noise_key;
static unsigned long op_seq;
static BG *
bg_state(id self)
{
	return (BG *)((char *)self + bg_offset);
}
static id
mk_layer(const char *cls)
{
	id l = MID(CLS(cls), "layer");
	return l ? (SID(l, "setActions:", mak4_no_layer_actions()), l) : l;
}
static id
sub0(id l)
{
	id s = l ? MID(l, "sublayers") : nil;
	return CNT(s) ? AT(s, 0) : nil;
}
static CGColorRef
cached_srgb(const double rgba[4])
{
	static struct {
		double c[4];
		CGColorRef ref;
	} cache[4];
	static size_t next;
	size_t i;
	for (i = 0; i < LEN(cache); i++)
		if (cache[i].ref && !memcmp(cache[i].c, rgba, 32))
			return cache[i].ref;
	i = next++ % LEN(cache), mak4_rel((id)cache[i].ref),
	memcpy(cache[i].c, rgba, 32);
	return cache[i].ref =
	               CGColorCreateSRGB(rgba[0], rgba[1], rgba[2], rgba[3]);
}
static void
norm_cfg(PC *c, int fs, int integ, double pose)
{
	if (fs)
		c->floating = 0, c->floatingness = 0.0;
	else if (integ && c->floating)
		c->floatingness = pose;
}
void
mak4_panel_bg_set_docked(BOOL d)
{
	bg_docked = d;
}
double
mak4_panel_bg_floatingness(void)
{
	return bg_floatingness;
}
void
mak4_panel_bg_set_floatingness(double f)
{
	bg_floatingness = f;
}
static const char *
assets_cstr(id cfg)
{
	id v = G(cfg, "panelAssets");
	return K(v, "NSString") ? mak4_utf8(v) : NULL;
}
const char *
mak4_panel_bg_location(id cfg)
{
	id v = G(cfg, "location");
	return K(v, "NSString") && !strcmp(mak4_utf8(v), "bottom") ? "bottom" :
	                                                             "top";
}
id
mak4_panel_bg_color(id cfg)
{
	return mak4_surface_color(
		G(cfg, "background"),
		MSG4(id, CLS("NSColor"),
		     "colorWithSRGBRed:green:blue:alpha:", CGFloat, 0.16,
		     CGFloat, 0.18, CGFloat, 0.20, CGFloat, 1.0));
}
PI
mak4_panel_bg_fixed_margins(id cfg, id *err)
{
	const char *path = assets_cstr(cfg);
	double m[4] = { 0 };
	char eb[256] = "";
	if (path && !PM(margins_err)(path, PBG(location)(cfg), m, eb, 256))
		return err ? (*err = STR(eb)) : 0, (PI){ 0 };
	return (PI){ (int)lround(m[0]), (int)lround(m[1]), (int)lround(m[2]),
	             (int)lround(m[3]) };
}
id
mak4_panel_bg_presentation_config(id cfg, BOOL fs)
{
	id res;
	if (fs ? (!mak4_flag(G(cfg, "floating")) && !G(cfg, "floatingness")) :
	         (!mak4_flag(G(cfg, "integrated")) ||
	          !mak4_flag(G(cfg, "floating"))))
		return cfg;
	res = mak4_ar(MID(cfg, "mutableCopy"));
	return fs ? mak4_put(res, "floating", mak4_boolean(0)) : (void)0,
	       mak4_put(res, "floatingness",
	                mak4_number(fs ? 0.0 : bg_floatingness)),
	       res;
}
static SF
bg_surf(id cfg, CGRect fr, BOOL fs, double pose)
{
	PC c = mak4_surface_config(cfg);
	norm_cfg(&c, fs != 0, mak4_flag(G(cfg, "integrated")), pose);
	return mak4_surface_lcfg(c, fr, PBG(fixed_margins)(cfg, NULL));
}
SF
mak4_panel_bg_surface(id cfg, id scr, BOOL fs)
{
	return bg_surf(cfg, scr ? mak4_frame(scr) : CGRectZero, fs,
	               bg_floatingness);
}
CGRect
mak4_panel_bg_coverage_region(id cfg, id scr, BOOL fs)
{
	CGRect fr;
	return scr ? (fr = mak4_frame(scr),
	              mak4_coverage_region(bg_surf(cfg, fr, fs, 1.0).window,
	                                   fr, PBG(location)(cfg), 1)) :
	             CGRectZero;
}
static PA *
load_assets(const char *dir, const char *loc, const SF *d, const SF *f,
            char *eb, size_t ec)
{
	const SF *ss[2] = { d, f };
	FPR parts[MAK4_FRAME_PARTS];
	PA *a = PM(assets_retain)(dir, loc, eb, ec);
	int i;
	for (i = 0; a && i < 2; i++)
		if (ss[i] &&
		    !mak4_frame_assets_layout(
			    PM(assets_frame)(a), PM(assets_side)(a),
			    ss[i]->frame.size.width, ss[i]->frame.size.height,
			    ss[i]->borders, parts, NULL, NULL, eb, ec))
			PM(assets_release)(a), a = NULL;
	return a;
}
static id
val_assets(const char *dir, const char *loc, const SF *s, CGFloat sc,
           const char *kind)
{
	char eb[256] = "Invalid panel geometry", msg[320];
	PA *a = (sc == 1.0 || sc == 2.0) ?
	                load_assets(dir, loc, s, NULL, eb, 256) :
	                NULL;
	return a ? (PM(assets_release)(a), nil) :
	           (snprintf(msg, 320, "ERROR: %s: %s\n", kind, eb), STR(msg));
}
id
mak4_panel_bg_validate(id cfg)
{
	const char *err = mak4_surface_validate(cfg), *loc, *assets;
	char odir[PATH_MAX], mb[320];
	id merr = nil, msg, scrs, scr;
	unsigned long i, n;
	int have_op;
	if (err)
		return STR(err);
	if (!(assets = assets_cstr(cfg)))
		return nil;
	if (PBG(fixed_margins)(cfg, &merr), mak4_length(merr))
		return snprintf(mb, 320, "ERROR: panel: %s\n",
		                mak4_utf8(merr)),
		       STR(mb);
	loc = PBG(location)(cfg), snprintf(odir, PATH_MAX, "%s/solid", assets);
	have_op = access(odir, F_OK) == 0;
	for (scrs = mak4_screens(), i = 0, n = CNT(scrs); i < n; i++) {
		SF s;
		CGFloat sc = GETD((scr = AT(scrs, i)), "backingScaleFactor");
		s = PBG(surface)(
			cfg, scr,
			mak4_native_fullscreen(mak4_screen_display(scr)) != 0);
		if ((msg = val_assets(assets, loc, &s, sc, "panel")) ||
		    (have_op &&
		     (msg = val_assets(odir, loc, &s, sc, "opaque panel"))))
			return msg;
	}
	return nil;
}
static CGImageRef
noise_tile_image(int str)
{
	static int cstr;
	static CGImageRef cimg;
	uint32_t x[34], v;
	int32_t wd;
	struct timeval tv;
	CGContextRef ctx;
	unsigned char *px;
	int i;
	if (str <= 0 || (cimg && cstr == str))
		return str <= 0 ? NULL : cimg;
	if (!(ctx = mak4_frame_context(NOISE_DIM, NOISE_DIM)))
		return NULL;
	px = CGBitmapContextGetData(ctx), gettimeofday(&tv, NULL),
	wd = (int32_t)(tv.tv_usec / 1000);
	for (x[0] = (uint32_t)(wd ? wd : (wd = 1)), i = 1; i < 31; i++)
		wd = 16807 * (wd % 127773) - 2836 * (wd / 127773),
		x[i] = (uint32_t)(wd < 0 ? (wd += 2147483647) : wd);
	for (; i < 34; i++)
		x[i] = x[i - 31];
	for (; i < 344 + NOISE_DIM * NOISE_DIM; i++) {
		v = x[(i - 31) % 34] + x[(i - 3) % 34], x[i % 34] = v;
		if (i >= 344)
			memset(px + (i - 344) * 4,
			       (uint8_t)((v >> 1) % (uint32_t)str), 4);
	}
	mak4_rel((id)cimg), cimg = CGBitmapContextCreateImage(ctx);
	return cstr = cimg ? str : 0, CGContextRelease(ctx), cimg;
}
static void
fx_sync_noise(id fx)
{
	id n = WGET(fx, &noise_key);
	if (n)
		mak4_tx_begin(),
			SHID(n, mak4_int(mak4_assoc(fx, &fx_gate_key)) ||
			                !mak4_int(mak4_assoc(
						fx, &fx_noise_want_key))),
			mak4_tx_commit();
}
static void
fx_set_gate(id fx, unsigned bit, int off)
{
	id cur;
	unsigned fl, nx;
	if (!fx ||
	    (cur = mak4_assoc(fx, &fx_gate_key), fl = (unsigned)mak4_int(cur),
	     nx = off ? (fl | bit) : (fl & ~bit), cur && nx == fl))
		return;
	mak4_setassoc(fx, &fx_gate_key, mak4_num_u(nx)),
		PM(material_set_enabled)(fx, nx == 0u), fx_sync_noise(fx);
}
static id
mk_op_anim(const char *cls)
{
	id a = MSG1(id, CLS(cls), "animationWithKeyPath:", id, STR("opacity"));
	return MV1(a, "setDuration:", double, MAK4_PANEL_LONG_DURATION / 1e3),
	       a;
}
void
mak4_panel_bg_animate_opacity(id tr, id op, double tgt, BOOL anim)
{
	const double *oc = PM(out_cubic);
	int chg, has_op, anm;
	float vis;
	id fx, pres, a;
	double from;
	unsigned long seq;
	if (!tr || !op)
		return;
	has_op = MID(op, "contents") != nil || CNT(MID(op, "sublayers"));
	vis = (tgt == 1.0 && has_op) ? 0.0f : 1.0f, fx = WGET(tr, &fx_key);
	if (!anim && GETF(op, "opacity") == (float)tgt &&
	    GETF(tr, "opacity") == vis &&
	    (tgt == 0.0 ? MB(op, "isHidden") :
	                  !has_op || !MB(op, "isHidden")) &&
	    !AKEY(op, "panelOpacity") && !AKEY(tr, "translucentVisibility"))
		return fx_set_gate(fx, 1, vis == 0.0f);
	seq = ++op_seq, mak4_setassoc(tr, &op_gen_key, mak4_num_u(seq));
	if (!anim) {
		mak4_tx_begin(), SFLT(op, "setOpacity:", (float)tgt),
			SFLT(tr, "setOpacity:", vis), RANM(op, "panelOpacity"),
			RANM(tr, "translucentVisibility");
		if ((has_op && tgt > 0.0) || tgt == 0.0)
			SHID(op, tgt == 0.0);
		return mak4_tx_commit(), fx_set_gate(fx, 1, vis == 0.0f);
	}
	if (vis != 0.0f)
		fx_set_gate(fx, 1, 0);
	if (has_op && tgt > 0.0)
		SHID(op, NO);
	if ((chg = GETF(op, "opacity") != (float)tgt)) {
		pres = MID(op, "presentationLayer");
		from = GETF(pres ? pres : op, "opacity");
		mak4_tx_begin(), SFLT(op, "setOpacity:", (float)tgt),
			mak4_tx_commit();
		if (fabs(from - tgt) < 1e-6)
			RANM(op, "panelOpacity");
		else
			a = mk_op_anim("CABasicAnimation"),
			SID(a, "setFromValue:", mak4_number(from)),
			SID(a, "setToValue:", mak4_number(tgt)),
			SID(a, "setTimingFunction:",
			    MSG4(id, CLS("CAMediaTimingFunction"),
			         "functionWithControlPoints::::", float,
			         (float)oc[0], float, (float)oc[1], float,
			         (float)oc[2], float, (float)oc[3])),
			MV2(op, "addAnimation:forKey:", id, a, id,
			    STR("panelOpacity"));
	}
	anm = AKEY(op, "panelOpacity") != nil;
	if (!anm) {
		if (vis == 0.0f)
			fx_set_gate(fx, 1, 1);
		if (tgt == 0.0 && GETF(op, "opacity") == 0.0f)
			SHID(op, YES);
	} else if (vis == 0.0f || tgt == 0.0) {
		struct mak4_weak *tw = mak4_weak_new(tr),
				 *ow = mak4_weak_new(op);
		dispatch_after(
			dispatch_time(DISPATCH_TIME_NOW,
			              (int64_t)MAK4_PANEL_LONG_DURATION *
			                      NSEC_PER_MSEC),
			dispatch_get_main_queue(), ^{
			  id t0 = mak4_weak_load(tw), o0 = mak4_weak_load(ow);
			  mak4_weak_release(tw), mak4_weak_release(ow);
			  if (t0 &&
			      mak4_u64v(mak4_assoc(t0, &op_gen_key)) == seq) {
				  if (vis == 0.0f)
					  fx_set_gate(WGET(t0, &fx_key), 1, 1);
				  else if (o0 && GETF(o0, "opacity") == 0.0f &&
				           !AKEY(o0, "panelOpacity"))
					  mak4_tx_begin(), SHID(o0, YES),
						  mak4_tx_commit();
			  }
			  mak4_rel(t0), mak4_rel(o0);
			});
	}
	if (!chg && GETF(tr, "opacity") == vis)
		return;
	mak4_tx_begin(), SFLT(tr, "setOpacity:", vis),
		RANM(tr, "translucentVisibility");
	if (vis == 0.0f && anm) {
		id v[2] = { mak4_integer(1), mak4_integer(0) },
		   t[2] = { v[1], v[0] };
		a = mk_op_anim("CAKeyframeAnimation"),
		SID(a, "setValues:", NSARR(v, 2)),
		SID(a, "setKeyTimes:", NSARR(t, 2)),
		SID(a, "setCalculationMode:", kCAAnimationDiscrete),
		MV2(tr, "addAnimation:forKey:", id, a, id,
		    STR("translucentVisibility"));
	}
	mak4_tx_commit();
}
static void
release_slots(Slot *slots, size_t n)
{
	size_t i;
	for (i = 0; slots && i < n; i++)
		PM(assets_release)(slots[i].frame_assets),
			PM(assets_release)(slots[i].opaque_assets),
			mak4_rel((id)slots[i].docked_mask),
			mak4_rel((id)slots[i].floating_mask),
			mak4_rel(slots[i].noise_mask);
	free(slots);
}
static void
reset_bg(BG *s)
{
	release_slots(s->slots, s->slot_count),
		s->slots = NULL, s->slot_count = 0,
		PM(shadow_release)(&s->shadow_tiles),
		mak4_rel((id)s->fallback_color), s->fallback_color = NULL,
		s->have_shadow = s->have_theme = 0;
}
static id
content_in_panel(id panel)
{
	id subs = panel ? MID(MID(panel, "contentView"), "subviews") : nil, v;
	unsigned long i, n = CNT(subs);
	for (i = 0; i < n; i++)
		if (v = AT(subs, i),
		    mak4_eqs(MID(v, "identifier"), "mak4.panel-artwork"))
			return v;
	return nil;
}
void
mak4_panel_bg_set_visible(id panel, BOOL visible)
{
	id art, subs, fx;
	if ((art = content_in_panel(panel)) &&
	    CNT((subs = MID(art, "subviews"))) &&
	    K((fx = AT(subs, 0)), "NSVisualEffectView"))
		fx_set_gate(fx, 2, !visible);
}
static id
panel_layers(id panel)
{
	id art = content_in_panel(panel), subs;
	unsigned long n;
	return art && (n = CNT((subs = MID(art, "subviews")))) ?
	               MID(MID(AT(subs, n - 1), "layer"), "sublayers") :
	               nil;
}
static CGRect
local_rect(CGRect w, CGRect f, double x, double y, double rw, double rh)
{
	return R(w.origin.x - f.origin.x + x,
	         CGRectGetMaxY(w) - f.origin.y - y - rh, rw, rh);
}
static struct mak4_panel_shadow
calc_shadow(const ShA *tiles, const struct mak4_panel_geometry *g,
            const struct mak4_panel_continuous *cg)
{
	struct mak4_panel_size sz[8];
	PI h = { tiles->hints[0], tiles->hints[1], tiles->hints[2],
	         tiles->hints[3] };
	int t;
	for (t = 0; t < 8; t++)
		sz[t] = (struct mak4_panel_size){ tiles->sizes[t][0],
		                                  tiles->sizes[t][1] };
	return cg ? PM(shadow_layout_continuous)(*cg, sz, h) :
	            PM(shadow_layout)(*g, sz, h);
}
static CGRect
shadow_frame(SF s, int have_sh, const ShA *tiles)
{
	PI p = have_sh ? calc_shadow(tiles, &s.geometry, NULL).padding :
	                 (PI){ 0 };
	return R(s.window.origin.x - p.left, s.window.origin.y - p.bottom,
	         s.window.size.width + p.left + p.right,
	         s.window.size.height + p.top + p.bottom);
}
static id
sync_replicator(id rx, id ry, id tile, int nearest, CGRect bnd, CGRect tf,
                double dx, double dy, double *cdx, double *cdy, long nx,
                long ny, CGImageRef img, CGFloat sc)
{
	int i;
	if (!rx || !ry || !tile) {
		rx = mk_layer("CAReplicatorLayer"),
		ry = mk_layer("CAReplicatorLayer"), tile = mk_layer("CALayer");
		SID(tile, "setContentsGravity:", kCAGravityResize),
			MV1(tile, "setEdgeAntialiasingMask:", unsigned int, 0);
		if (nearest)
			SID(tile, "setMinificationFilter:", kCAFilterNearest),
				SID(tile, "setMagnificationFilter:",
				    kCAFilterNearest);
		SID(ry, "addSublayer:", tile), SID(rx, "addSublayer:", ry);
	}
	if (!img)
		return rx;
	for (i = 0; i < 2; i++) {
		struct transform3d t3 = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0,
		                            0, 0, 0, 1 } };
		id r = i ? ry : rx;
		long n = i ? (ny < 1 ? 1 : ny) : (nx < 1 ? 1 : nx);
		double d = i ? dy : dx, *c = i ? cdy : cdx;
		SFRAME(r, bnd);
		if (ML(r, "instanceCount") != n)
			MV1(r, "setInstanceCount:", long, n);
		if (!c || *c != d)
			t3.m[12 + i] = d,
				  MV1(r, "setInstanceTransform:",
				      struct transform3d, t3),
				  (c ? (*c = d) : 0);
	}
	return SFRAME(tile, tf), SCNT(tile, img), SSC(tile, sc), rx;
}
static void
apply_mask_image(id ml, CGImageRef img, CGRect bnd, CGFloat sc)
{
	CGRect ctr = R(0, 0, 1, 1);
	double mw = (double)CGImageGetWidth(img);
	if (mw < lround(bnd.size.width * sc) && mw > 2)
		ctr = R(((mw - 2.0) / 2.0) / mw, 0, 2.0 / mw, 1.0);
	SCNT(ml, img), SSC(ml, sc), SFRAME(ml, bnd);
	if (!CGRectEqualToRect(MRECT(ml, "contentsCenter"), ctr))
		MV1(ml, "setContentsCenter:", CGRect, ctr);
}
static id
ensure_artwork(id panel, CGRect fr)
{
	id fx = MKV("NSVisualEffectView", CGRectZero), view, noise, ov, subs,
	   l, nl, vs[3];
	int t;
	if (!PM(material_install)(fx))
		return CFRelease(fx), nil;
	view = MKV("NSView", R(0, 0, fr.size.width, fr.size.height)),
	noise = MKV("NSView", CGRectZero),
	ov = MKV("NSView", mak4_bounds(view));
	SID(view, "setIdentifier:", STR("mak4.panel-artwork")),
		MV1(view, "setAutoresizingMask:", unsigned long, 18UL),
		MV1(ov, "setAutoresizingMask:", unsigned long, 18UL),
		MV1(fx, "setBlendingMode:", long, 0),
		MV1(fx, "setState:", long, 1), SBOOL(noise, "setHidden:", YES);
	vs[0] = fx, vs[1] = noise, vs[2] = ov;
	for (t = 0; t < 3; t++)
		SBOOL(vs[t], "setWantsLayer:", YES),
			SID(view, "addSubview:", vs[t]), CFRelease(vs[t]);
	nl = MID(noise, "layer"),
	SID(nl, "setActions:", mak4_no_layer_actions()),
	SBOOL(nl, "setMasksToBounds:", YES),
	SID(nl, "addSublayer:",
	    sync_replicator(nil, nil, nil, 1, CGRectZero, CGRectZero, 0, 0,
	                    NULL, NULL, 0, 0, NULL, 0)),
	WSET(fx, &noise_key, noise), subs = mak4_arr();
	for (t = 0; t < SHL + 2; t++)
		l = t < SHL ? mk_layer("CALayer") :
		              MID(CLS("CALayer"), "layer"),
		t < SHL ? SID(l, "setContentsGravity:", kCAGravityResize) :
		t == SHL + 1 ? SFLT(l, "setOpacity:", 0.0f) :
			       (void)0,
		mak4_add(subs, l);
	SID(MID(ov, "layer"), "setSublayers:", subs),
		WSET(AT(subs, SHL), &fx_key, fx),
		MSG3(void, MID(panel, "contentView"),
		     "addSubview:positioned:relativeTo:", id, view, long, -1L,
		     id, nil);
	return mak4_ar(view);
}
static void
clear_piece_layer(id l, int m)
{
	if (m & 1)
		SCNT(l, NULL);
	if (m & 2)
		SBG(l, NULL);
	if ((m & 4) && CNT(MID(l, "sublayers")))
		SID(l, "setSublayers:", nil);
	if ((m & 4) && MB(l, "masksToBounds"))
		SBOOL(l, "setMasksToBounds:", NO);
}
static void
configure_piece_layer(id l, const FPR *pr, double ph, CGFloat sc, int upd)
{
	const struct mak4_frame_piece *p = pr->piece;
	if (!p || pr->w <= 0.0 || pr->h <= 0.0)
		return SHID(l, YES), upd ? clear_piece_layer(l, 7) : (void)0;
	SHID(l, NO), SFRAME(l, R(pr->x, ph - pr->y - pr->h, pr->w, pr->h));
	if (p->solid)
		return upd || !MSG(CGColorRef, l, "backgroundColor") ?
		               (clear_piece_layer(l, 5),
		                SBG(l, cached_srgb(p->rgba))) :
		               (void)0;
	if (p->tile && p->w > 0.0 && p->h > 0.0) {
		id rx = sub0(l), ry = sub0(rx);
		int nr = !K(rx, "CAReplicatorLayer") ||
		         !K(ry, "CAReplicatorLayer") ||
		         CNT(MID(ry, "sublayers")) != 1;
		if (upd)
			clear_piece_layer(l, 3);
		if (!MB(l, "masksToBounds"))
			SBOOL(l, "setMasksToBounds:", YES);
		rx = sync_replicator(
			nr ? nil : rx, nr ? nil : ry, nr ? nil : sub0(ry), 0,
			R(0, 0, pr->w, pr->h), R(0, pr->h - p->h, p->w, p->h),
			p->w, -p->h, NULL, NULL, (long)ceil(pr->w / p->w),
			(long)ceil(pr->h / p->h), p->image, sc);
		if (nr)
			SID(l, "setSublayers:", NSARR(&rx, 1));
		return;
	}
	if (upd || MID(l, "contents") != (id)p->image)
		clear_piece_layer(l, 6), SCNT(l, p->image), SSC(l, sc);
}
static id
apply_pieces(id parent, const FPR *parts, double h, CGFloat sc, int upd)
{
	id subs = MID(parent, "sublayers"), sub;
	int i;
	if (CNT(subs) != MAK4_FRAME_PARTS) {
		for (subs = mak4_arr(), i = 0; i < MAK4_FRAME_PARTS; i++)
			sub = mk_layer("CALayer"),
			SID(sub, "setContentsGravity:", kCAGravityResize),
			MV1(sub, "setEdgeAntialiasingMask:", unsigned int, 0),
			mak4_add(subs, sub);
		SID(parent, "setSublayers:", subs);
	}
	for (i = 0; i < MAK4_FRAME_PARTS; i++)
		configure_piece_layer(AT(subs, i), &parts[i], h, sc, upd);
	return subs;
}
static void
apply_nine_slice(id host, CGRect pr, PA *assets, unsigned borders, CGFloat sc,
                 int with_bg, CGColorRef fb, int upd)
{
	const struct mak4_frame_assets *fa = PM(assets_frame)(assets);
	const char *side = PM(assets_side)(assets);
	FPR parts[MAK4_FRAME_PARTS], mparts[MAK4_FRAME_PARTS];
	int composed = 0;
	double w = pr.size.width, h = pr.size.height;
	id subs, ctr, mr;
	SFRAME(host, pr), SSC(host, sc), SCNT(host, NULL);
	if (!fa || !side || w <= 0.0 || h <= 0.0 ||
	    !mak4_frame_assets_layout(fa, side, w, h, borders, parts,
	                              &composed, mparts, NULL, 0)) {
		if (CNT(MID(host, "sublayers")))
			SID(host, "setSublayers:", nil);
		return SBG(host, with_bg ? fb : NULL);
	}
	SBG(host, NULL), subs = apply_pieces(host, parts, h, sc, upd),
			 ctr = AT(subs, MAK4_FRAME_CENTER);
	if (composed) {
		if (!(mr = MID(ctr, "mask")))
			SID(ctr, "setMask:", (mr = mk_layer("CALayer")));
		SFRAME(mr, R(0, 0, w, h)), SSC(mr, sc),
			apply_pieces(mr, mparts, h, sc, upd);
	} else if (MID(ctr, "mask"))
		SID(ctr, "setMask:", nil);
}
static int
cache_slot_views(Slot *sl, id panel)
{
	id art, subs, layers, nl, m;
	int t;
	if (sl->artwork)
		return 1;
	if (!(art = content_in_panel(panel)) ||
	    CNT((subs = MID(art, "subviews"))) < 2)
		return 0;
	sl->effect = AT(subs, 0), sl->noise = CNT(subs) >= 3 ? AT(subs, 1) : 0;
	layers = MID(MID(AT(subs, CNT(subs) - 1), "layer"), "sublayers");
	if (!K(sl->effect, "NSVisualEffectView") || CNT(layers) < SHL + 2)
		return sl->effect = sl->noise = nil, 0;
	sl->artwork = art, sl->frame_layer = AT(layers, SHL),
	sl->opaque_layer = AT(layers, SHL + 1);
	for (t = 0; t < SHL; t++)
		sl->shadow_layers[t] = AT(layers, t);
	if (sl->noise && (nl = MID(sl->noise, "layer"))) {
		sl->noise_layer = nl;
		if (!sl->noise_mask && (m = MID(nl, "mask")))
			sl->noise_mask = (id)CFRetain(m);
		sl->noise_rx = sub0(nl), sl->noise_ry = sub0(sl->noise_rx),
		sl->noise_tile = sub0(sl->noise_ry);
	}
	return 1;
}
static void
apply_slot_noise(Slot *sl, CGRect pr, CGImageRef mimg)
{
	int want = sl->scale > 1.0 && sl->noise_strength > 0 &&
	           sl->strength > 0,
	    wchg = want != sl->noise_want_cached,
	    need = mimg && !(CGImageGetWidth(mimg) == 1 &&
	                     CGImageGetHeight(mimg) == 1);
	id nl = sl->noise_layer, m;
	CGRect fr;
	if (wchg)
		sl->noise_want_cached = want,
		mak4_setassoc(sl->effect, &fx_noise_want_key,
		              mak4_integer(want));
	if (!sl->noise)
		return;
	SFRAME(sl->noise, pr), fr = R(0, 0, pr.size.width, pr.size.height);
	if (nl && !need && sl->noise_masked) {
		if (MID(nl, "mask"))
			SID(nl, "setMask:", nil);
		if (!MB(nl, "masksToBounds"))
			SBOOL(nl, "setMasksToBounds:", YES);
		sl->noise_masked = 0;
	} else if (nl && need) {
		if (!sl->noise_mask &&
		    (m = (m = MID(nl, "mask")) ? m : mk_layer("CALayer")))
			sl->noise_mask = (id)CFRetain(m);
		if (sl->noise_mask)
			(sl->noise_masked != 1 &&
			                 MID(nl, "mask") != sl->noise_mask ?
			         SID(nl, "setMask:", sl->noise_mask) :
			         (void)0),
				sl->noise_masked = 1,
				apply_mask_image(sl->noise_mask, mimg, fr,
				                 sl->scale);
	}
	if (want && sl->noise_rx && sl->noise_ry && sl->noise_tile) {
		double tp = (double)NOISE_DIM / sl->scale;
		sync_replicator(sl->noise_rx, sl->noise_ry, sl->noise_tile, 1,
		                fr, R(0, 0, tp, tp), tp, tp, &sl->noise_dx,
		                &sl->noise_dy, (long)ceil(pr.size.width / tp),
		                (long)ceil(pr.size.height / tp),
		                noise_tile_image(sl->noise_strength),
		                sl->scale);
	}
	if (wchg)
		fx_sync_noise(sl->effect);
}
static void
apply_slot_pose(Slot *sl, id panel, double pose, const ShA *tiles, int have_sh,
                CGColorRef fb, int force)
{
	PC cfg;
	struct mak4_panel_rect dsp;
	struct mak4_panel_continuous cg;
	struct mak4_panel_shadow sh = { 0 };
	CGRect sf = sl ? sl->screen_frame : CGRectZero, wr, pr;
	int wk, swap, t;
	CGImageRef mimg;
	if (!sl || !panel || !cache_slot_views(sl, panel))
		return;
	cfg = sl->config, pose = sl->fullscreen ? 0.0 : CLAMP01(pose);
	norm_cfg(&cfg, sl->fullscreen, sl->floating, pose);
	dsp = (struct mak4_panel_rect){ lround(sf.origin.x), 0,
	                                lround(sf.size.width),
	                                lround(sf.size.height) };
	cg = PM(layout_continuous)(cfg, dsp, dsp.w, sl->fixed, 0);
	wr = R(cg.window.x, CGRectGetMaxY(sf) - cg.window.y - cg.window.h,
	       cg.window.w, cg.window.h);
	pr = local_rect(wr, sl->base_frame, cg.frame.x, cg.frame.y, cg.frame.w,
	                cg.frame.h);
	wk = sl->floating && !sl->fullscreen && pose > 1e-6,
	swap = force || wk != sl->endpoint_kind,
	mimg = wk ? sl->floating_mask : sl->docked_mask;
	SFRAME(sl->effect, pr);
	if (swap) {
		char ident[128];
		int ce = sl->contrast.enabled != 0;
		snprintf(ident, 128, "%d/%d/%ld/%ld/%ld/%d/%p", sl->strength,
		         ce, lround((ce ? sl->contrast.contrast : 1) * 1e3),
		         lround((ce ? sl->contrast.intensity : 1) * 1e3),
		         lround((ce ? sl->contrast.saturation : 1) * 1e3), wk,
		         (const void *)mimg);
		if (!mak4_eqs(MID(sl->effect, "identifier"), ident))
			SID(sl->effect, "setIdentifier:", STR(ident));
		if (!PM(material_configure)(sl->effect, sl->strength,
		                            sl->contrast, mimg, pr.size,
		                            sl->scale))
			fprintf(stderr,
			        "Panel: cannot configure panel material\n");
		else
			PM(material_set_scale)(sl->effect,
			                       sl->scale > 1.0 ? 0.5 : 1.0);
	} else
		PM(material_resize)(sl->effect, pr.size);
	apply_slot_noise(sl, pr, mimg);
	if (have_sh && tiles)
		sh = calc_shadow(tiles, NULL, &cg);
	for (t = 0; t < SHL; t++) {
		id tile = sl->shadow_layers[t];
		const struct mak4_panel_shadow_tile *st = &sh.tiles[t];
		const double *ts = tiles ? tiles->sizes[t] : NULL;
		CGRect crop;
		if (!have_sh || st->dest.w <= 0 || st->dest.h <= 0) {
			if (force || !MB(tile, "isHidden"))
				SCNT(tile, NULL), SHID(tile, YES);
			continue;
		}
		crop = R(st->crop.x / ts[0],
		         1.0 - (st->crop.y + st->crop.h) / ts[1],
		         st->crop.w / ts[0], st->crop.h / ts[1]);
		SHID(tile, NO),
			SFRAME(tile,
			       local_rect(wr, sl->base_frame, st->dest.x,
			                  st->dest.y, st->dest.w, st->dest.h)),
			SCNT(tile, tiles->tiles[t]), SSC(tile, sl->scale);
		if (!CGRectEqualToRect(MRECT(tile, "contentsRect"), crop))
			MV1(tile, "setContentsRect:", CGRect, crop);
	}
	apply_nine_slice(sl->frame_layer, pr, sl->frame_assets, cg.borders,
	                 sl->scale, 1, fb, swap);
	if (!force && MB(sl->opaque_layer, "isHidden"))
		sl->opaque_dirty = 1;
	else
		apply_nine_slice(sl->opaque_layer, pr, sl->opaque_assets,
		                 cg.borders, sl->scale, 0, NULL,
		                 swap || sl->opaque_dirty),
			sl->opaque_dirty = 0,
			SHID(sl->opaque_layer,
			     GETF(sl->opaque_layer, "opacity") == 0.0f &&
			             !AKEY(sl->opaque_layer, "panelOpacity"));
	sl->pose = pose, sl->endpoint_kind = wk, sl->current_panel_rect = pr,
	sl->current_borders = cg.borders;
}
static CGImageRef
slot_mask(const Slot *slots, size_t count, id wcopy, const char *dir,
          const char *loc, int stretch, CGFloat sc, int wf, const SF *tgt,
          id *err_msg)
{
	char eb[256] = "", msg[320];
	CGImageRef img;
	size_t k;
	for (k = 0; k < count; k++) {
		const Slot *pr = &slots[k];
		PC pcfg = pr->config;
		SF ps;
		CGImageRef cand = wf ? pr->floating_mask : pr->docked_mask;
		if (!cand || pr->scale != sc ||
		    (GETD(AT(wcopy, k), "backingScaleFactor") == pr->scale) !=
		            stretch)
			continue;
		if (wf)
			pcfg.floatingness = 1.0;
		else if (pr->fullscreen || pr->floating)
			pcfg.floating = 0, pcfg.floatingness = 0.0;
		ps = mak4_surface_lcfg(pcfg, pr->screen_frame, pr->fixed);
		if (ps.borders == tgt->borders &&
		    CGSizeEqualToSize(ps.frame.size, tgt->frame.size))
			return CGImageRetain(cand);
	}
	img = (stretch ? PM(stretch_mask) : PM(mask))(
		dir, loc, tgt->borders, tgt->frame.size.width,
		tgt->frame.size.height, sc, eb, 256);
	if (!img && err_msg)
		snprintf(msg, 320, "Cannot render panel blur mask: %s", eb),
			*err_msg = STR(msg);
	return img;
}
static id
bg_init(id self, SEL cmd)
{
	BG *s;
	return (self = MSUPER(id, self, objc_getClass("NSObject"), cmd)) ?
	               (s = bg_state(self),
	                s->windows = MC("NSMutableArray", "new"),
	                s->regions = MC("NSMutableArray", "new"), self) :
	               nil;
}
static void
bg_dealloc(id self, SEL cmd)
{
	BG *s = bg_state(self);
	reset_bg(s), free(s->targets), free(s->base_frames), free(s->poses),
		free(s->theme_assets), mak4_assign(&s->windows, nil),
		mak4_assign(&s->regions, nil);
	MSUPER(void, self, objc_getClass("NSObject"), cmd);
}
static id
bg_obj_prop(id self, SEL cmd)
{
	BG *s = bg_state(self);
	return sel_getName(cmd)[0] == 'w' ? s->windows : s->regions;
}
static size_t
bg_target_count(id self, SEL cmd)
{
	return (void)cmd, bg_state(self)->target_count;
}
static const SPT *
bg_space_targets(id self, SEL cmd)
{
	return (void)cmd, bg_state(self)->targets;
}
static CGRect
bg_rect_at(id self, SEL cmd, size_t i)
{
	BG *s = bg_state(self);
	return sel_getName(cmd)[0] == 'p' ?
	               (i < s->slot_count ? s->slots[i].current_panel_rect :
	                                    CGRectZero) :
	               (i < s->base_frame_count ? s->base_frames[i] :
	                                          CGRectZero);
}
static void
bg_add_target(id self, SEL cmd, const SPT *tgt)
{
	BG *s = bg_state(self);
	size_t nx;
	SPT *g;
	if ((void)cmd, !tgt)
		return;
	if (s->target_count == s->target_cap) {
		nx = s->target_cap ? s->target_cap * 2 : 4;
		if (!(g = realloc(s->targets, nx * sizeof(*g))))
			return;
		s->targets = g, s->target_cap = nx;
	}
	s->targets[s->target_count++] = *tgt;
}
static void
bg_set_poses(id self, SEL cmd, const double *poses, size_t count)
{
	BG *s = bg_state(self);
	double *g;
	if ((void)cmd,
	    !poses || !count ||
	            (count > s->pose_cap &&
	             (!(g = realloc(s->poses, count * sizeof(*g))) ?
	                      1 :
	                      (s->poses = g, s->pose_cap = count, 0))))
		return (void)(s->pose_count = 0);
	memcpy(s->poses, poses, count * sizeof(*poses));
	s->pose_count = count;
}
static id
bg_content_in_panel(id self, SEL cmd, id panel)
{
	return (void)self, (void)cmd, content_in_panel(panel);
}
static id
bg_coverage(id self, SEL cmd, id cfg)
{
	CFArrayRef a = mak4_background_coverage((CFDictionaryRef)cfg);
	return (void)self, (void)cmd, a ? mak4_ar((id)a) : nil;
}
static int
bg_opacity_mode(BG *s, id cfg, const char *assets)
{
	const char *want = assets ? assets : "";
	id mode = G(cfg, "opacityMode");
	if (!s->have_theme || !s->theme_assets ||
	    strcmp(s->theme_assets, want))
		free(s->theme_assets),
			s->theme_assets = strdup(want),
			s->theme_adaptive =
				PM(theme_read)(assets).adaptiveTransparency,
			s->have_theme = s->theme_assets != NULL;
	return PM(opacity_mode)(K(mode, "NSString") ? mak4_utf8(mode) : 0,
	                        s->theme_adaptive);
}
static void
bg_apply_appearance_full(id self, SEL cmd, id cfg, id cov, id idx,
                         BOOL (^covered)(CGRect, uint64_t), BOOL anim)
{
	BG *s = bg_state(self);
	struct mak4_panel_appearance app = { MAK4_PANEL_ADAPTIVE, 0, 0, 1, 0 };
	id layers, frl, opl, pc;
	int pcov, cflt;
	double ref, opt;
	unsigned long i, n;
	if ((void)cmd, !cfg || CNT(s->windows) != CNT(s->regions))
		return;
	app.mode = bg_opacity_mode(s, cfg, assets_cstr(cfg));
	cflt = mak4_flag(G(cfg, "floating"));
	pc = G(cfg, "panelCovered");
	pcov = mak4_flag(pc);
	ref = !pc && !covered && cov ? mak4_coverage_primary_height() : 0;
	for (i = 0, n = CNT(s->windows); i < n; i++) {
		Slot *sl = i < s->slot_count ? &s->slots[i] : NULL;
		CGRect reg;
		if (idx &&
		    !MSG1(BOOL, idx, "containsIndex:", unsigned long, i))
			continue;
		app.floating = cflt && !(i < s->target_count &&
		                         s->targets[i].fullscreen);
		reg = MRECT(AT(s->regions, i), "rectValue");
		app.screenCovered =
			pc ? pcov :
			covered ?
			     covered(reg, i < s->target_count ?
			                          s->targets[i].space :
			                          0) :
			     mak4_windows_cover((CFArrayRef)cov, reg, ref);
		if (sl && sl->frame_layer && sl->opaque_layer)
			frl = sl->frame_layer, opl = sl->opaque_layer;
		else if (CNT((layers = panel_layers(AT(s->windows, i)))) <
		         SHL + 2)
			continue;
		else
			frl = AT(layers, SHL), opl = AT(layers, SHL + 1);
		opt = PM(appearance_resolve)(app).opaque ? 1.0 : 0.0;
		if (opt > 0.0 && sl && sl->opaque_dirty)
			mak4_tx_begin(),
				apply_nine_slice(opl, sl->current_panel_rect,
				                 sl->opaque_assets,
				                 sl->current_borders,
				                 sl->scale, 0, NULL, 1),
				mak4_tx_commit(), sl->opaque_dirty = 0;
		PBG(animate_opacity)(frl, opl, opt, anim);
	}
}
static void
bg_apply_appearance(id self, SEL cmd, id cfg)
{
	(void)cmd, bg_apply_appearance_full(self, NULL, cfg,
	                                    bg_coverage(self, NULL, cfg), nil,
	                                    NULL, YES);
}
static BOOL
bg_update_with_config(id self, SEL cmd, id cfg, const SPT *tgts, size_t count,
                      id hosts, BOOL upd_app, id *error)
{
	BG *s = bg_state(self);
	id cov = upd_app ? bg_coverage(self, NULL, cfg) : nil,
	   sval = G(cfg, "shadow"), err_msg = nil, wcopy = nil, nregs = nil;
	CGColorRef fb =
		CGColorRetain(MSG(CGColorRef, PBG(color)(cfg), "CGColor"));
	struct mak4_blur blur = mak4_surface_blur(cfg);
	PC bcfg = mak4_surface_config(cfg);
	const char *assets = assets_cstr(cfg), *loc = PBG(location)(cfg);
	char odir[PATH_MAX], eb[256] = "", msg[320];
	ShA tiles = { 0 };
	PI fxm = PBG(fixed_margins)(cfg, NULL);
	Slot *nslots = NULL;
	SPT *ntgts = NULL;
	CGRect *nbfr = NULL;
	double shared = bg_floatingness;
	int have_sh, have_op = 0, str, integ = mak4_flag(G(cfg, "integrated"));
	size_t i;
	(void)cmd;
	have_sh = (sval ? mak4_flag(sval) : 1) && assets &&
	          PM(shadow)(assets, &tiles, eb, 256);
	s->have_theme = 0;
	if (bg_opacity_mode(s, cfg, assets) != 2 && assets)
		snprintf(odir, PATH_MAX, "%s/solid", assets),
			have_op = access(odir, F_OK) == 0;
	str = blur.strength < 0 ? 0 : blur.strength > 15 ? 15 : blur.strength;
	if (CNT(hosts) != count || (count && !tgts)) {
		fprintf(stderr,
		        "Panel: background hosts (%lu) do not match Space "
		        "targets (%zu)\n",
		        CNT(hosts), count);
		DIE("Panel hosts do not match their Space targets");
	}
	wcopy = hosts ? MID(hosts, "mutableCopy") :
	                MC("NSMutableArray", "new"),
	nregs = MC("NSMutableArray", "new");
	if (!wcopy || !nregs ||
	    (count && (!(nslots = calloc(count, sizeof(*nslots))) ||
	               !(ntgts = malloc(count * sizeof(*ntgts))) ||
	               !(nbfr = calloc(count, sizeof(*nbfr))))))
		DIE("Out of memory");
	if (count)
		memcpy(ntgts, tgts, count * sizeof(*ntgts));
	for (i = 0; i < count; i++) {
		id scr = tgts[i].screen, pnl = AT(wcopy, i), art;
		PC scfg = bcfg;
		SF sf, dsf, fsf;
		CGRect sfr, fr, cur, wfr;
		CGFloat sc;
		int flt_d, is_anim, gap, wf, stretch;
		double pose;
		const SF *fp;
		Slot *sl = &nslots[i];
		if (!scr || !pnl)
			DIE("Missing screen or panel host window");
		sfr = mak4_frame(scr), sc = GETD(scr, "backingScaleFactor"),
		sc = sc <= 0 ? 1.0 : sc;
		pose = tgts[i].fullscreen ?
		               0.0 :
		               CLAMP01(i < s->pose_count ? s->poses[i] :
		                                           shared);
		bg_floatingness = pose,
		flt_d = bcfg.floating && !tgts[i].fullscreen,
		is_anim = flt_d && integ;
		norm_cfg(&scfg, tgts[i].fullscreen != 0, integ, pose);
		sf = mak4_surface_lcfg(scfg, sfr, fxm),
		fr = shadow_frame(sf, have_sh, &tiles), dsf = fsf = sf;
		for (gap = 0; flt_d && gap <= MAK4_PANEL_FLOATING_GAP; gap++) {
			PC pc = bcfg;
			SF ts;
			pc.floatingness =
				(double)gap / MAK4_PANEL_FLOATING_GAP;
			ts = mak4_surface_lcfg(pc, sfr, fxm);
			fr = CGRectUnion(fr,
			                 shadow_frame(ts, have_sh, &tiles));
			if (is_anim && !gap)
				dsf = ts;
			if (is_anim && gap == MAK4_PANEL_FLOATING_GAP)
				fsf = ts;
		}
		nbfr[i] = fr;
		if (!(art = content_in_panel(pnl)) &&
		    !(art = ensure_artwork(pnl, fr)))
			DIE("Unsupported panel material contract");
		if (!mak4_space_bind(pnl, &tgts[i]))
			DIE("Native menu-Space assignment unavailable");
		cur = mak4_frame(pnl);
		wfr = fr;
		if (tgts[i].fullscreen && mak4_visible(pnl) &&
		    CGSizeEqualToSize(cur.size, fr.size) &&
		    fabs(cur.origin.x - fr.origin.x) < 1e-6)
			wfr.origin.y = cur.origin.y;
		if (!CGRectEqualToRect(cur, wfr))
			MV2(pnl, "setFrame:display:", CGRect, wfr, BOOL, NO);
		SFRAME(art, mak4_bounds(MID(pnl, "contentView")));
		mak4_add(nregs, mak4_rectval(PBG(coverage_region)(
					cfg, scr, tgts[i].fullscreen != 0)));
		sl->config = scfg, sl->fixed = fxm, sl->screen_frame = sfr,
		sl->base_frame = fr, sl->scale = sc, sl->floating = is_anim,
		sl->fullscreen = tgts[i].fullscreen != 0, sl->strength = str,
		sl->noise_strength = blur.noise, sl->contrast = blur.contrast,
		sl->pose = pose,
		sl->endpoint_kind = sl->noise_want_cached = sl->noise_masked =
			-1,
		sl->noise_dx = sl->noise_dy = -1.0;
		if (!assets)
			continue;
		stretch = GETD(pnl, "backingScaleFactor") == sc,
		fp = is_anim ? &fsf : NULL;
		if (!(sl->frame_assets =
		              load_assets(assets, loc, &dsf, fp, eb, 256))) {
			snprintf(msg, 320, "Cannot render panel artwork: %s",
			         eb);
			DIE(msg);
		}
		for (wf = 0; wf <= is_anim; wf++)
			if (!(*(wf ? &sl->floating_mask : &sl->docked_mask) =
			              slot_mask(nslots, i, wcopy, assets, loc,
			                        stretch, sc, wf,
			                        wf ? &fsf : &dsf, &err_msg)))
				goto fail;
		if (have_op)
			sl->opaque_assets =
				load_assets(odir, loc, &dsf, fp, eb, 256);
	}
	if (count) {
		mak4_tx_begin();
		for (i = 0; i < count; i++)
			apply_slot_pose(&nslots[i], AT(wcopy, i),
			                nslots[i].pose, &tiles, have_sh, fb,
			                1);
		mak4_tx_commit();
	}
	reset_bg(s),
		s->slots = nslots, s->slot_count = count, mak4_rel(s->windows),
		s->windows = wcopy, mak4_rel(s->regions), s->regions = nregs,
		free(s->targets), s->targets = ntgts,
		s->target_cap = s->target_count = count, free(s->base_frames),
		s->base_frames = nbfr, s->base_frame_count = count,
		s->shadow_tiles = tiles, s->have_shadow = have_sh,
		s->fallback_color = fb, bg_floatingness = shared;
	if (upd_app)
		bg_apply_appearance_full(self, NULL, cfg, cov, nil, NULL, YES);
	return YES;
fail:
	release_slots(nslots, count), free(ntgts), free(nbfr), mak4_rel(wcopy),
		mak4_rel(nregs), CGColorRelease(fb),
		bg_floatingness = shared, PM(shadow_release)(&tiles);
	return error ? (*error = err_msg) : 0, NO;
}
static BOOL
bg_update_poses(id self, SEL cmd, const double *poses, size_t count)
{
	BG *s = bg_state(self);
	size_t i;
	int began = 0;
	if ((void)cmd,
	    !poses || count != s->slot_count || count != CNT(s->windows))
		return NO;
	for (bg_set_poses(self, NULL, poses, count), i = 0; i < count; i++) {
		double pose = s->slots[i].fullscreen ? 0.0 : CLAMP01(poses[i]);
		if (fabs(s->slots[i].pose - pose) < 1e-6 &&
		    s->slots[i].endpoint_kind >= 0)
			continue;
		if (!began)
			mak4_tx_begin(), began = 1;
		apply_slot_pose(&s->slots[i], AT(s->windows, i), pose,
		                &s->shadow_tiles, s->have_shadow,
		                s->fallback_color, 0);
	}
	return began ? mak4_tx_commit() : (void)0, YES;
}
static void
bg_clear(id self, SEL cmd)
{
	BG *s = bg_state(self);
	unsigned long i, n = CNT(s->windows);
	id view;
	for ((void)cmd, reset_bg(s), i = 0; i < n; i++)
		if ((view = content_in_panel(AT(s->windows, i))))
			MV(view, "removeFromSuperview");
	MV(s->windows, "removeAllObjects"), MV(s->regions, "removeAllObjects"),
		s->target_count = s->base_frame_count = 0;
}
static double
bg_panel_opacity(id self, SEL cmd)
{
	BG *s = bg_state(self);
	id l;
	return (void)cmd,
	       CNT(s->windows) && CNT(s->windows) == CNT(s->regions) &&
	                       CNT((l = panel_layers(AT(s->windows, 0)))) >=
	                               SHL + 2 ?
	               GETF(AT(l, SHL + 1), "opacity") :
	               0.0;
}
static Class
init_bg_class(void *stub, uintptr_t arg)
{
	static const struct mak4_method_spec specs[] = {
		{ (IMP)bg_init, "init" },
		{ (IMP)bg_dealloc, "dealloc" },
		{ (IMP)bg_obj_prop, "@@:|windows regions" },
		{ (IMP)bg_target_count, "Q@:|targetCount" },
		{ (IMP)bg_space_targets, "^v@:|spaceTargets" },
		{ (IMP)bg_add_target, "v@:^v|addTarget:" },
		{ (IMP)bg_rect_at,
		  "{CGRect={CGPoint=dd}{CGSize=dd}}@:Q|baseFrameAtIndex: "
		  "panelFrameAtIndex:" },
		{ (IMP)bg_set_poses, "v@:^dQ|setPoses:count:" },
		{ (IMP)bg_update_poses, "B@:^dQ|updatePoses:count:" },
		{ (IMP)bg_content_in_panel, "@@:@|contentInPanel:" },
		{ (IMP)bg_update_with_config,
		  "B@:@^vQ@B^@|updateWithConfig:targets:count:hosts:"
		  "updateAppearance:error:" },
		{ (IMP)bg_apply_appearance, "v@:@|applyAppearance:" },
		{ (IMP)bg_apply_appearance_full,
		  "v@:@@@?B|applyAppearance:coverage:indices:covered:"
		  "animate:" },
		{ (IMP)bg_clear, "v@:|clear" },
		{ (IMP)bg_panel_opacity, "d@:|panelOpacity" },
	};
	Class type;
	if ((void)stub, (void)arg, bg_class)
		return bg_class;
	if ((type = mak4_define_class_spec("NSObject", "MAK4PanelBackground",
	                                   sizeof(BG), specs, LEN(specs),
	                                   &bg_offset)))
		mak4_class_method(object_getClass((id)type),
		                  "coverage:", (IMP)bg_coverage, "@@:@");
	return bg_class = type;
}
id
mak4_panel_bg_create(void)
{
	Class cls = init_bg_class(NULL, 0);
	return cls ? mak4_ar(MID(MID((id)cls, "alloc"), "init")) : nil;
}
MAK4_CLASS_STUB(mak4_panel_bg_stub, "MAK4PanelBackground", init_bg_class);
