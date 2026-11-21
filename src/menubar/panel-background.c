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
#include "noise.h"
#include "panel-geometry.h"
#include "spaces.h"
#include "surface.h"
#include "panel-background.h"
#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define CLAMP01(v) ((v) < 0.0 ? 0.0 : (v) > 1.0 ? 1.0 : (v))
#define NOISE_DIM 64
static inline void
layer_set_hidden(id l, BOOL h)
{
	if (MB(l, "isHidden") != h)
		MV1(l, "setHidden:", BOOL, h);
}
static inline void
layer_set_scale(id l, CGFloat s)
{
	if (MSG(CGFloat, l, "contentsScale") != s)
		MV1(l, "setContentsScale:", CGFloat, s);
}
static inline void
layer_set_contents(id l, CGImageRef i)
{
	if (MID(l, "contents") != (id)i)
		MV1(l, "setContents:", CGImageRef, i);
}
static inline void
layer_set_bg_color(id l, CGColorRef c)
{
	if (MSG(CGColorRef, l, "backgroundColor") != c)
		MV1(l, "setBackgroundColor:", CGColorRef, c);
}
#define DIE(m)                    \
        do {                      \
                err_msg = STR(m); \
                goto fail;        \
        } while (0)
extern id const kCAGravityResize, kCAAnimationDiscrete, kCAFilterNearest;
typedef struct mkd_panel_config PC;
typedef struct mkd_panel_insets PI;
typedef struct mkd_surface SF;
typedef struct mkd_space_target SPT;
typedef struct mkd_panel_assets PA;
typedef struct mkd_panel_shadow_assets ShA;
typedef struct mkd_frame_piece_rect FPR;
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
	struct mkd_contrast contrast;
	double pose, noise_dx, noise_dy;
	PA *frame_assets, *opaque_assets;
	struct mkd_frame_resolved frame_res, opaque_res;
	int frame_res_ok, opaque_res_ok;
	SF opaque_dsf, opaque_fsf;
	int opaque_has_fsf, mask_stretch;
	CGImageRef docked_mask, floating_mask;
	id artwork, effect, noise, noise_layer, noise_mask;
	id noise_rx, noise_ry, noise_tile;
	id frame_layer, opaque_layer,
		shadow_layers[MKD_PANEL_BG_SHADOW_LAYERS];
};
struct mkd_panel_bg {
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
	char *theme_assets, *opaque_dir, *opaque_loc, *mask_dir, *mask_loc;
};
typedef struct panel_bg_slot Slot;
typedef struct mkd_panel_bg BG;
static double bg_floatingness = 1.0;
static char fx_gate_key, fx_noise_want_key, op_gen_key, op_opaque_key, fx_key,
	noise_key;
static unsigned long op_seq;
static id
mk_layer(const char *cls)
{
	id l = MID(CLS(cls), "layer");
	return l ? (MV1(l, "setActions:", id, mkd_no_layer_actions()), l) : l;
}
static id
sub0(id l)
{
	id s = l ? MID(l, "sublayers") : nil;
	return mkd_count(s) ? mkd_at(s, 0) : nil;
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
	i = next++ % LEN(cache);
	mkd_rel((id)cache[i].ref);
	memcpy(cache[i].c, rgba, 32);
	return cache[i].ref =
	               CGColorCreateSRGB(rgba[0], rgba[1], rgba[2], rgba[3]);
}
static void
norm_cfg(PC *c, int fs, int integ, double pose)
{
	if (fs) {
		c->floating = 0;
		c->floatingness = 0.0;
	} else if (integ && c->floating)
		c->floatingness = pose;
}
double
mkd_panel_bg_floatingness(void)
{
	return bg_floatingness;
}
void
mkd_panel_bg_set_floatingness(double f)
{
	bg_floatingness = f;
}
static const char *
assets_cstr(id cfg)
{
	id v = mkd_get(cfg, "panelAssets");
	return mkd_kind(v, "NSString") ? mkd_utf8(v) : NULL;
}
static const char *
mkd_panel_bg_location(id cfg)
{
	id v = mkd_get(cfg, "location");
	return mkd_kind(v, "NSString") && !strcmp(mkd_utf8(v), "bottom") ?
	               "bottom" :
	               "top";
}
static id
mkd_panel_bg_color(id cfg)
{
	return mkd_surface_color(
		mkd_get(cfg, "background"),
		MSG4(id, CLS("NSColor"),
		     "colorWithSRGBRed:green:blue:alpha:", CGFloat, 0.16,
		     CGFloat, 0.18, CGFloat, 0.20, CGFloat, 1.0));
}
PI
mkd_panel_bg_fixed_margins(id cfg, id *err)
{
	const char *path = assets_cstr(cfg);
	double m[4] = { 0 };
	char eb[256] = "";
	if (path && !mkd_panel_margins_err(path, mkd_panel_bg_location(cfg),
	                                    m, eb, 256))
		return err ? (*err = STR(eb)) : 0, (PI){ 0 };
	return (PI){ (int)lround(m[0]), (int)lround(m[1]), (int)lround(m[2]),
	             (int)lround(m[3]) };
}
id
mkd_panel_bg_presentation_config(id cfg, BOOL fs)
{
	id res;
	if (fs ? (!mkd_flag(mkd_get(cfg, "floating")) &&
	          !mkd_get(cfg, "floatingness")) :
	         (!mkd_flag(mkd_get(cfg, "integrated")) ||
	          !mkd_flag(mkd_get(cfg, "floating"))))
		return cfg;
	res = mkd_ar(MID(cfg, "mutableCopy"));
	return fs ? mkd_put(res, "floating", mkd_boolean(0)) : (void)0,
	       mkd_put(res, "floatingness",
	                mkd_number(fs ? 0.0 : bg_floatingness)),
	       res;
}
static SF
bg_surf(id cfg, CGRect fr, BOOL fs, double pose)
{
	PC c = mkd_surface_config(cfg);
	norm_cfg(&c, fs != 0, mkd_flag(mkd_get(cfg, "integrated")), pose);
	return mkd_surface_lcfg(c, fr,
	                         mkd_panel_bg_fixed_margins(cfg, NULL));
}
SF
mkd_panel_bg_surface(id cfg, id scr, BOOL fs)
{
	return bg_surf(cfg, scr ? mkd_frame(scr) : CGRectZero, fs,
	               bg_floatingness);
}
CGRect
mkd_panel_bg_coverage_region(id cfg, id scr, BOOL fs)
{
	CGRect fr;
	return scr ? (fr = mkd_frame(scr),
	              mkd_coverage_region(bg_surf(cfg, fr, fs, 1.0).window,
	                                   fr, mkd_panel_bg_location(cfg),
	                                   1)) :
	             CGRectZero;
}
static PA *
load_assets(const char *dir, const char *loc, const SF *d, const SF *f,
            char *eb, size_t ec)
{
	const SF *ss[2] = { d, f };
	FPR parts[MKD_FRAME_PARTS];
	PA *a = mkd_panel_assets_retain(dir, loc, eb, ec);
	int i;
	for (i = 0; a && i < 2; i++)
		if (ss[i] &&
		    !mkd_frame_assets_layout(
			    mkd_panel_assets_frame(a),
			    mkd_panel_assets_side(a), ss[i]->frame.size.width,
			    ss[i]->frame.size.height, ss[i]->borders, parts,
			    NULL, NULL, eb, ec)) {
			mkd_panel_assets_release(a);
			a = NULL;
		}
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
	return a ? (mkd_panel_assets_release(a), nil) :
	           (snprintf(msg, 320, "ERROR: %s: %s\n", kind, eb), STR(msg));
}
id
mkd_panel_bg_validate(id cfg)
{
	const char *err = mkd_surface_validate(cfg), *loc, *assets;
	char odir[PATH_MAX], mb[320];
	id merr = nil, msg, scrs, scr;
	unsigned long i, n;
	int have_op;
	if (err)
		return STR(err);
	if (!(assets = assets_cstr(cfg)))
		return nil;
	if (mkd_panel_bg_fixed_margins(cfg, &merr), mkd_length(merr)) {
		snprintf(mb, 320, "ERROR: panel: %s\n", mkd_utf8(merr));
		return STR(mb);
	}
	loc = mkd_panel_bg_location(cfg);
	snprintf(odir, PATH_MAX, "%s/solid", assets);
	have_op = access(odir, F_OK) == 0;
	for (scrs = mkd_screens(), i = 0, n = mkd_count(scrs); i < n; i++) {
		SF s;
		CGFloat sc = MSG(CGFloat, ((scr = mkd_at(scrs, i))),
		                 "backingScaleFactor");
		s = mkd_panel_bg_surface(
			cfg, scr,
			mkd_native_fullscreen(mkd_screen_display(scr)) != 0);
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
	CGContextRef ctx;
	unsigned char *px;

	if (str <= 0 || (cimg && cstr == str))
		return str <= 0 ? NULL : cimg;
	if (!(ctx = mkd_frame_context(NOISE_DIM, NOISE_DIM)))
		return NULL;
	px = CGBitmapContextGetData(ctx);
	mkd_kwin_noise_fill(px, NOISE_DIM * NOISE_DIM, 4, str);
	mkd_rel((id)cimg);
	cimg = CGBitmapContextCreateImage(ctx);
	cstr = cimg ? str : 0;
	CGContextRelease(ctx);
	return cimg;
}
static void
fx_sync_noise(id fx)
{
	id n = mkd_wassoc_get(fx, &noise_key);
	if (n) {
		mkd_tx_begin();
		layer_set_hidden(n, mkd_int(mkd_assoc(fx, &fx_gate_key)) ||
		                            !mkd_int(mkd_assoc(
						    fx, &fx_noise_want_key)));
		mkd_tx_commit();
	}
}
static void
fx_set_gate(id fx, unsigned bit, int off)
{
	id cur;
	unsigned fl, nx;
	if (!fx ||
	    (cur = mkd_assoc(fx, &fx_gate_key), fl = (unsigned)mkd_int(cur),
	     nx = off ? (fl | bit) : (fl & ~bit), cur && nx == fl))
		return;
	mkd_setassoc(fx, &fx_gate_key, mkd_num_u(nx));
	mkd_panel_material_set_enabled(fx, nx == 0u);
	fx_sync_noise(fx);
}
static id
mk_op_anim(const char *cls)
{
	id a = MSG1(id, CLS(cls), "animationWithKeyPath:", id,
	            (id)CFSTR("opacity"));
	MV1(a, "setDuration:", double, MKD_PANEL_LONG_DURATION / 1e3);
	return a;
}
static int
op_hides_fx(id op)
{
	id v = op ? mkd_assoc(op, &op_opaque_key) : nil;
	return v ? mkd_int(v) != 0 : 1;
}
void
mkd_panel_bg_animate_opacity(id tr, id op, double tgt, BOOL anim)
{
	const double *oc = mkd_panel_out_cubic;
	int chg, has_op, anm, hide_fx;
	float vis;
	id fx, pres, a;
	double from;
	unsigned long seq;
	if (!tr || !op)
		return;
	has_op = MID(op, "contents") != nil || mkd_count(MID(op, "sublayers"));
	vis = (tgt == 1.0 && has_op) ? 0.0f : 1.0f;
	hide_fx = vis == 0.0f && op_hides_fx(op);
	fx = mkd_wassoc_get(tr, &fx_key);
	if (!anim && MSG(float, op, "opacity") == (float)tgt &&
	    MSG(float, tr, "opacity") == vis &&
	    (tgt == 0.0 ? MB(op, "isHidden") :
	                  !has_op || !MB(op, "isHidden")) &&
	    !MSG1(id, op, "animationForKey:", id, (id)CFSTR("panelOpacity")) &&
	    !MSG1(id, tr, "animationForKey:", id,
	          (id)CFSTR("translucentVisibility")))
		return fx_set_gate(fx, 1, hide_fx);
	if (!anim) {
		seq = ++op_seq;
		mkd_setassoc(tr, &op_gen_key, mkd_num_u(seq));
		mkd_tx_begin();
		MV1(op, "setOpacity:", float, ((float)tgt));
		MV1(tr, "setOpacity:", float, vis);
		MV1(op, "removeAnimationForKey:", id,
		    (id)CFSTR("panelOpacity"));
		MV1(tr, "removeAnimationForKey:", id,
		    (id)CFSTR("translucentVisibility"));
		if ((has_op && tgt > 0.0) || tgt == 0.0)
			layer_set_hidden(op, tgt == 0.0);
		mkd_tx_commit();
		return fx_set_gate(fx, 1, hide_fx);
	}
	if (!hide_fx)
		fx_set_gate(fx, 1, 0);
	if (has_op && tgt > 0.0) {
		mkd_tx_begin();
		layer_set_hidden(op, NO);
		mkd_tx_commit();
	}
	chg = MSG(float, op, "opacity") != (float)tgt;
	if (!chg && MSG(float, tr, "opacity") == vis &&
	    MSG1(id, op, "animationForKey:", id, (id)CFSTR("panelOpacity")))
		return;
	seq = ++op_seq;
	mkd_setassoc(tr, &op_gen_key, mkd_num_u(seq));
	if (chg) {
		pres = MID(op, "presentationLayer");
		from = MSG(float, (pres ? pres : op), "opacity");
		mkd_tx_begin();
		MV1(op, "setOpacity:", float, ((float)tgt));
		if (fabs(from - tgt) < 1e-6) {
			MV1(op, "removeAnimationForKey:", id,
			    (id)CFSTR("panelOpacity"));
		} else {
			if (hide_fx || tgt == 0.0) {
				struct mkd_weak *tw = mkd_weak_new(tr);
				struct mkd_weak *ow = mkd_weak_new(op);
				void (^done)(void) = ^{
				  id t0 = mkd_weak_load(tw);
				  id o0 = mkd_weak_load(ow);
				  mkd_weak_release(tw);
				  mkd_weak_release(ow);
				  if (t0 && mkd_u64v(mkd_assoc(
						    t0, &op_gen_key)) == seq) {
					  if (hide_fx)
						  fx_set_gate(
							  mkd_wassoc_get(
								  t0, &fx_key),
							  1, 1);
					  else if (o0 &&
						   MSG(float, o0, "opacity") ==
						           0.0f) {
						  mkd_tx_begin();
						  layer_set_hidden(o0, YES);
						  mkd_tx_commit();
					  }
				  }
				  mkd_rel(t0);
				  mkd_rel(o0);
				};
				MV1(CLS("CATransaction"),
				    "setCompletionBlock:", id, (id)done);
			}
			a = mk_op_anim("CABasicAnimation");
			MV1(a, "setFromValue:", id, mkd_number(from));
			MV1(a, "setToValue:", id, mkd_number(tgt));
			MV1(a, "setTimingFunction:", id,
			    MSG4(id, CLS("CAMediaTimingFunction"),
			         "functionWithControlPoints::::", float,
			         (float)oc[0], float, (float)oc[1], float,
			         (float)oc[2], float, (float)oc[3]));
			MV2(op, "addAnimation:forKey:", id, a, id,
			    (id)CFSTR("panelOpacity"));
		}
		mkd_tx_commit();
	}
	anm = MSG1(id, op, "animationForKey:", id,
	           (id)CFSTR("panelOpacity")) != nil;
	if (!anm) {
		if (hide_fx)
			fx_set_gate(fx, 1, 1);
		if (tgt == 0.0 && MSG(float, op, "opacity") == 0.0f) {
			mkd_tx_begin();
			layer_set_hidden(op, YES);
			mkd_tx_commit();
		}
	}
	if (!chg && MSG(float, tr, "opacity") == vis)
		return;
	mkd_tx_begin();
	MV1(tr, "setOpacity:", float, vis);
	MV1(tr, "removeAnimationForKey:", id,
	    (id)CFSTR("translucentVisibility"));
	if (vis == 0.0f && anm) {
		id v[2] = { mkd_integer(1), mkd_integer(0) },
		   t[2] = { v[1], v[0] };
		a = mk_op_anim("CAKeyframeAnimation");
		MV1(a, "setValues:", id,
		    MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *,
		         v, unsigned long, 2));
		MV1(a, "setKeyTimes:", id,
		    MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *,
		         t, unsigned long, 2));
		MV1(a, "setCalculationMode:", id, kCAAnimationDiscrete);
		MV2(tr, "addAnimation:forKey:", id, a, id,
		    (id)CFSTR("translucentVisibility"));
	}
	mkd_tx_commit();
}
static void
release_slots(Slot *slots, size_t n)
{
	size_t i;
	for (i = 0; slots && i < n; i++) {
		mkd_panel_assets_release(slots[i].frame_assets);
		mkd_panel_assets_release(slots[i].opaque_assets);
		mkd_rel((id)slots[i].docked_mask);
		mkd_rel((id)slots[i].floating_mask);
		mkd_rel(slots[i].noise_mask);
	}
	free(slots);
}
static void
reset_bg(BG *s)
{
	release_slots(s->slots, s->slot_count);
	s->slots = NULL;
	s->slot_count = 0;
	mkd_panel_shadow_release(&s->shadow_tiles);
	mkd_rel((id)s->fallback_color);
	s->fallback_color = NULL;
	s->have_shadow = s->have_theme = 0;
}
static id
content_in_panel(id panel)
{
	id subs = panel ? MID(MID(panel, "contentView"), "subviews") : nil, v;
	unsigned long i, n = mkd_count(subs);
	for (i = 0; i < n; i++)
		if (v = mkd_at(subs, i),
		    mkd_eqs(MID(v, "identifier"), "makde.panel-artwork"))
			return v;
	return nil;
}
void
mkd_panel_bg_set_visible(id panel, BOOL visible)
{
	id art, subs, fx;
	if ((art = content_in_panel(panel)) &&
	    mkd_count((subs = MID(art, "subviews"))) &&
	    mkd_kind((fx = mkd_at(subs, 0)), "NSVisualEffectView"))
		fx_set_gate(fx, 2, !visible);
}
static id
panel_layers(id panel)
{
	id art = content_in_panel(panel), subs;
	unsigned long n;
	return art && (n = mkd_count((subs = MID(art, "subviews")))) ?
	               MID(MID(mkd_at(subs, n - 1), "layer"), "sublayers") :
	               nil;
}
static CGRect
local_rect(CGRect w, CGRect f, double x, double y, double rw, double rh)
{
	return CGRectMake(w.origin.x - f.origin.x + x,
	                  CGRectGetMaxY(w) - f.origin.y - y - rh, rw, rh);
}
static struct mkd_panel_shadow
calc_shadow(const ShA *tiles, const struct mkd_panel_geometry *g,
            const struct mkd_panel_continuous *cg)
{
	struct mkd_panel_size sz[8];
	PI h = { tiles->hints[0], tiles->hints[1], tiles->hints[2],
	         tiles->hints[3] };
	int t;
	for (t = 0; t < 8; t++)
		sz[t] = (struct mkd_panel_size){ tiles->sizes[t][0],
		                                  tiles->sizes[t][1] };
	return cg ? mkd_panel_shadow_layout_continuous(*cg, sz, h) :
	            mkd_panel_shadow_layout(*g, sz, h);
}
static CGRect
shadow_frame(SF s, int have_sh, const ShA *tiles)
{
	PI p = have_sh ? calc_shadow(tiles, &s.geometry, NULL).padding :
	                 (PI){ 0 };
	return CGRectMake(s.window.origin.x - p.left,
	                  s.window.origin.y - p.bottom,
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
		rx = mk_layer("CAReplicatorLayer");
		ry = mk_layer("CAReplicatorLayer");
		tile = mk_layer("CALayer");
		MV1(tile, "setContentsGravity:", id, kCAGravityResize);
		MV1(tile, "setEdgeAntialiasingMask:", unsigned int, 0);
		if (nearest) {
			MV1(tile, "setMinificationFilter:", id,
			    kCAFilterNearest);
			MV1(tile, "setMagnificationFilter:", id,
			    kCAFilterNearest);
		}
		MV1(ry, "addSublayer:", id, tile);
		MV1(rx, "addSublayer:", id, ry);
	}
	if (!img)
		return rx;
	for (i = 0; i < 2; i++) {
		struct transform3d t3 = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0,
		                            0, 0, 0, 1 } };
		id r = i ? ry : rx;
		long n = i ? (ny < 1 ? 1 : ny) : (nx < 1 ? 1 : nx);
		double d = i ? dy : dx, *c = i ? cdy : cdx;
		mkd_set_frame_if(r, bnd);
		if (ML(r, "instanceCount") != n)
			MV1(r, "setInstanceCount:", long, n);
		if (!c || *c != d) {
			t3.m[12 + i] = d;
			if (c) {
				MV1(r, "setInstanceTransform:",
				    struct transform3d, t3);
				*c = d;
			} else {
				struct transform3d cur =
					MSG(struct transform3d, r,
					    "instanceTransform");
				if (memcmp(&cur, &t3, sizeof(t3)) != 0)
					MV1(r, "setInstanceTransform:",
					    struct transform3d, t3);
			}
		}
	}
	mkd_set_frame_if(tile, tf);
	layer_set_contents(tile, img);
	layer_set_scale(tile, sc);
	return rx;
}

static void
apply_mask_image(id ml, CGImageRef img, CGRect bnd, CGFloat sc)
{
	CGRect ctr = mkd_panel_stretch_center((double)CGImageGetWidth(img),
	                                      bnd.size.width, sc);
	layer_set_contents(ml, img);
	layer_set_scale(ml, sc);
	mkd_set_frame_if(ml, bnd);
	if (!CGRectEqualToRect(MRECT(ml, "contentsCenter"), ctr))
		MV1(ml, "setContentsCenter:", CGRect, ctr);
}
static id
ensure_artwork(id panel, CGRect fr)
{
	id fx = MSG1(id, MID(CLS("NSVisualEffectView"), "alloc"),
	             "initWithFrame:", CGRect, CGRectZero),
	   view, noise, ov, subs, l, nl, vs[3];
	int t;
	if (!mkd_panel_material_install(fx)) {
		CFRelease(fx);
		return nil;
	}
	view = MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
	            CGRectMake(0, 0, fr.size.width, fr.size.height));
	noise = MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
	             CGRectZero);
	ov = MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
	          mkd_bounds(view));
	MV1(view, "setIdentifier:", id, STR("makde.panel-artwork"));
	MV1(view, "setAutoresizingMask:", unsigned long, 18UL);
	MV1(ov, "setAutoresizingMask:", unsigned long, 18UL);
	MV1(fx, "setBlendingMode:", long, 0);
	MV1(fx, "setState:", long, 1);
	MV1(noise, "setHidden:", BOOL, YES);
	vs[0] = fx;
	vs[1] = noise;
	vs[2] = ov;
	for (t = 0; t < 3; t++) {
		MV1(vs[t], "setWantsLayer:", BOOL, YES);
		MV1(view, "addSubview:", id, vs[t]);
		CFRelease(vs[t]);
	}
	nl = MID(noise, "layer");
	MV1(nl, "setActions:", id, mkd_no_layer_actions());
	MV1(nl, "setMasksToBounds:", BOOL, YES);
	MV1(nl, "addSublayer:", id,
	    sync_replicator(nil, nil, nil, 1, CGRectZero, CGRectZero, 0, 0,
	                    NULL, NULL, 0, 0, NULL, 0));
	mkd_wassoc_set(fx, &noise_key, noise);
	subs = mkd_arr();
	for (t = 0; t < MKD_PANEL_BG_SHADOW_LAYERS + 2; t++)
		l = t < MKD_PANEL_BG_SHADOW_LAYERS ?
		            mk_layer("CALayer") :
		            MID(CLS("CALayer"), "layer"),
		t < MKD_PANEL_BG_SHADOW_LAYERS ?
			MV1(l, "setContentsGravity:", id, kCAGravityResize) :
		t == MKD_PANEL_BG_SHADOW_LAYERS + 1 ?
			MV1(l, "setOpacity:", float, 0.0f) :
			(void)0,
		mkd_add(subs, l);
	MV1(MID(ov, "layer"), "setSublayers:", id, subs);
	mkd_wassoc_set(mkd_at(subs, MKD_PANEL_BG_SHADOW_LAYERS), &fx_key,
	                fx);
	MSG3(void, MID(panel, "contentView"),
	     "addSubview:positioned:relativeTo:", id, view, long, -1L, id,
	     nil);
	return mkd_ar(view);
}
static void
clear_piece_layer(id l, int m)
{
	if (m & 1)
		layer_set_contents(l, NULL);
	if (m & 2)
		layer_set_bg_color(l, NULL);
	if ((m & 4) && mkd_count(MID(l, "sublayers")))
		MV1(l, "setSublayers:", id, nil);
	if ((m & 4) && MB(l, "masksToBounds"))
		MV1(l, "setMasksToBounds:", BOOL, NO);
}
static void
configure_piece_layer(id l, const FPR *pr, double ph, CGFloat sc, int upd)
{
	const struct mkd_frame_piece *p = pr->piece;
	if (!p || pr->w <= 0.0 || pr->h <= 0.0)
		return layer_set_hidden(l, YES),
		       upd ? clear_piece_layer(l, 7) : (void)0;
	layer_set_hidden(l, NO);
	mkd_set_frame_if(l,
	                  CGRectMake(pr->x, ph - pr->y - pr->h, pr->w, pr->h));
	if (p->solid)
		return upd || !MSG(CGColorRef, l, "backgroundColor") ?
		               (clear_piece_layer(l, 5),
		                layer_set_bg_color(l, cached_srgb(p->rgba))) :
		               (void)0;
	if (p->tile && p->w > 0.0 && p->h > 0.0) {
		id rx = sub0(l), ry = sub0(rx);
		int nr = !mkd_kind(rx, "CAReplicatorLayer") ||
		         !mkd_kind(ry, "CAReplicatorLayer") ||
		         mkd_count(MID(ry, "sublayers")) != 1;
		if (upd)
			clear_piece_layer(l, 3);
		if (!MB(l, "masksToBounds"))
			MV1(l, "setMasksToBounds:", BOOL, YES);
		rx = sync_replicator(
			nr ? nil : rx, nr ? nil : ry, nr ? nil : sub0(ry), 0,
			CGRectMake(0, 0, pr->w, pr->h),
			CGRectMake(0, pr->h - p->h, p->w, p->h), p->w, -p->h,
			NULL, NULL, (long)ceil(pr->w / p->w),
			(long)ceil(pr->h / p->h), p->image, sc);
		if (nr)
			MV1(l, "setSublayers:", id,
			    MSG2(id, CLS("NSArray"), "arrayWithObjects:count:",
			         id *, &rx, unsigned long, 1));
		return;
	}
	if (upd || MID(l, "contents") != (id)p->image) {
		clear_piece_layer(l, 6);
		layer_set_contents(l, p->image);
		layer_set_scale(l, sc);
	}
}
static id
apply_pieces(id parent, const FPR *parts, double h, CGFloat sc, int upd)
{
	id subs = MID(parent, "sublayers"), sub;
	int i;
	if (mkd_count(subs) != MKD_FRAME_PARTS) {
		for (subs = mkd_arr(), i = 0; i < MKD_FRAME_PARTS; i++) {
			sub = mk_layer("CALayer");
			MV1(sub, "setContentsGravity:", id, kCAGravityResize);
			MV1(sub, "setEdgeAntialiasingMask:", unsigned int, 0);
			mkd_add(subs, sub);
		}
		MV1(parent, "setSublayers:", id, subs);
	}
	for (i = 0; i < MKD_FRAME_PARTS; i++)
		configure_piece_layer(mkd_at(subs, i), &parts[i], h, sc, upd);
	return subs;
}
static void
apply_nine_slice(id host, CGRect pr, const struct mkd_frame_resolved *res,
                 unsigned borders, CGFloat sc, int with_bg, CGColorRef fb,
                 int upd, int borders_chg)
{
	FPR parts[MKD_FRAME_PARTS], mparts[MKD_FRAME_PARTS];
	int composed = res ? res->composed : 0;
	double w = pr.size.width, h = pr.size.height;
	id subs, ctr, mr;
	mkd_set_frame_if(host, pr);
	if (upd) {
		layer_set_scale(host, sc);
		layer_set_contents(host, NULL);
	}
	if (!res || w <= 0.0 || h <= 0.0 ||
	    !mkd_frame_layout_resolved(res, w, h, borders, parts, mparts, NULL,
	                               0)) {
		if (!with_bg && (upd || borders_chg))
			mkd_setassoc(host, &op_opaque_key, mkd_integer(0));
		if (mkd_count(MID(host, "sublayers")))
			MV1(host, "setSublayers:", id, nil);
		return layer_set_bg_color(host, with_bg ? fb : NULL);
	}
	if (!with_bg && (upd || borders_chg)) {
		int opq;
		if (composed) {
			opq = parts[MKD_FRAME_CENTER].piece &&
			      parts[MKD_FRAME_CENTER].piece->opaque;
		} else {
			int k;
			opq = 1;
			for (k = 0; k < MKD_FRAME_PARTS; k++)
				if (parts[k].piece && parts[k].w > 0.0 &&
				    parts[k].h > 0.0 &&
				    !parts[k].piece->opaque) {
					opq = 0;
					break;
				}
		}
		mkd_setassoc(host, &op_opaque_key, mkd_integer(opq));
	}
	if (upd)
		layer_set_bg_color(host, NULL);
	subs = apply_pieces(host, parts, h, sc, upd);
	ctr = mkd_at(subs, MKD_FRAME_CENTER);
	if (composed) {
		if (!(mr = MID(ctr, "mask"))) {
			mr = mk_layer("CALayer");
			MV1(ctr, "setMask:", id, mr);
			layer_set_scale(mr, sc);
		} else if (upd) {
			layer_set_scale(mr, sc);
		}
		mkd_set_frame_if(mr, CGRectMake(0, 0, w, h));
		apply_pieces(mr, mparts, h, sc, upd);
	} else if (MID(ctr, "mask"))
		MV1(ctr, "setMask:", id, nil);
}
static int
cache_slot_views(Slot *sl, id panel)
{
	id art, subs, layers, nl, m;
	int t;
	if (sl->artwork)
		return 1;
	if (!(art = content_in_panel(panel)) ||
	    mkd_count((subs = MID(art, "subviews"))) < 2)
		return 0;
	sl->effect = mkd_at(subs, 0),
	sl->noise = mkd_count(subs) >= 3 ? mkd_at(subs, 1) : 0;
	layers = MID(MID(mkd_at(subs, mkd_count(subs) - 1), "layer"),
	             "sublayers");
	if (!mkd_kind(sl->effect, "NSVisualEffectView") ||
	    mkd_count(layers) < MKD_PANEL_BG_SHADOW_LAYERS + 2) {
		sl->effect = sl->noise = nil;
		return 0;
	}
	sl->artwork = art;
	sl->frame_layer = mkd_at(layers, MKD_PANEL_BG_SHADOW_LAYERS);
	sl->opaque_layer = mkd_at(layers, MKD_PANEL_BG_SHADOW_LAYERS + 1);
	for (t = 0; t < MKD_PANEL_BG_SHADOW_LAYERS; t++)
		sl->shadow_layers[t] = mkd_at(layers, t);
	if (sl->noise && (nl = MID(sl->noise, "layer"))) {
		sl->noise_layer = nl;
		if (!sl->noise_mask && (m = MID(nl, "mask")))
			sl->noise_mask = (id)CFRetain(m);
		sl->noise_rx = sub0(nl);
		sl->noise_ry = sub0(sl->noise_rx);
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
	if (wchg) {
		sl->noise_want_cached = want;
		mkd_setassoc(sl->effect, &fx_noise_want_key,
		              mkd_integer(want));
	}
	if (!sl->noise)
		return;
	mkd_set_frame_if(sl->noise, pr);
	fr = CGRectMake(0, 0, pr.size.width, pr.size.height);
	if (nl && !need && sl->noise_masked) {
		if (MID(nl, "mask"))
			MV1(nl, "setMask:", id, nil);
		if (!MB(nl, "masksToBounds"))
			MV1(nl, "setMasksToBounds:", BOOL, YES);
		sl->noise_masked = 0;
	} else if (nl && need) {
		if (!sl->noise_mask &&
		    (m = (m = MID(nl, "mask")) ? m : mk_layer("CALayer")))
			sl->noise_mask = (id)CFRetain(m);
		if (sl->noise_mask)
			(sl->noise_masked != 1 &&
			                 MID(nl, "mask") != sl->noise_mask ?
			         MV1(nl, "setMask:", id, sl->noise_mask) :
			         (void)0),
				sl->noise_masked = 1,
				apply_mask_image(sl->noise_mask, mimg, fr,
				                 sl->scale);
	}
	if (want && sl->noise_rx && sl->noise_ry && sl->noise_tile) {
		double tp = (double)NOISE_DIM / sl->scale;
		sync_replicator(
			sl->noise_rx, sl->noise_ry, sl->noise_tile, 1, fr,
			CGRectMake(0, 0, tp, tp), tp, tp, &sl->noise_dx,
			&sl->noise_dy, (long)ceil(pr.size.width / tp),
			(long)ceil(pr.size.height / tp),
			noise_tile_image(sl->noise_strength), sl->scale);
	}
	if (wchg)
		fx_sync_noise(sl->effect);
}
static CGImageRef slot_mask(const Slot *, size_t, id, const char *,
                            const char *, int, CGFloat, int, const SF *, id *);
static void
apply_slot_pose(BG *bg, Slot *sl, id panel, double pose, const ShA *tiles,
                int have_sh, CGColorRef fb, int force)
{
	PC cfg;
	struct mkd_panel_rect dsp;
	struct mkd_panel_continuous cg;
	struct mkd_panel_shadow sh = { 0 };
	CGRect sf = sl ? sl->screen_frame : CGRectZero, wr, pr;
	int wk, swap, t;
	CGImageRef mimg;
	if (!sl || !panel || !cache_slot_views(sl, panel))
		return;
	cfg = sl->config, pose = sl->fullscreen ? 0.0 : CLAMP01(pose);
	norm_cfg(&cfg, sl->fullscreen, sl->floating, pose);
	dsp = (struct mkd_panel_rect){ lround(sf.origin.x), 0,
	                                lround(sf.size.width),
	                                lround(sf.size.height) };
	cg = mkd_panel_layout_continuous(cfg, dsp, dsp.w, sl->fixed, 0);
	wr = CGRectMake(cg.window.x,
	                CGRectGetMaxY(sf) - cg.window.y - cg.window.h,
	                cg.window.w, cg.window.h);
	pr = local_rect(wr, sl->base_frame, cg.frame.x, cg.frame.y, cg.frame.w,
	                cg.frame.h);
	wk = sl->floating && !sl->fullscreen && pose > 1e-6;
	swap = force || wk != sl->endpoint_kind;
	if (!force && !swap && CGRectEqualToRect(pr, sl->current_panel_rect) &&
	    cg.borders == sl->current_borders) {
		sl->pose = pose;
		return;
	}
	mimg = wk ? sl->floating_mask : sl->docked_mask;
	if (!mimg && bg && bg->mask_dir && bg->mask_loc && sl->frame_assets) {
		mimg = slot_mask(bg->slots, bg->slot_count, bg->windows,
		                 bg->mask_dir, bg->mask_loc, sl->mask_stretch,
		                 sl->scale, wk,
		                 wk ? &sl->opaque_fsf : &sl->opaque_dsf, NULL);
		if (wk)
			sl->floating_mask = mimg;
		else
			sl->docked_mask = mimg;
	}
	mkd_set_frame_if(sl->effect, pr);
	if (swap) {
		char ident[128];
		int ce = sl->contrast.enabled != 0;
		snprintf(ident, 128, "%d/%d/%ld/%ld/%ld/%d/%p", sl->strength,
		         ce, lround((ce ? sl->contrast.contrast : 1) * 1e3),
		         lround((ce ? sl->contrast.intensity : 1) * 1e3),
		         lround((ce ? sl->contrast.saturation : 1) * 1e3), wk,
		         (const void *)mimg);
		if (!mkd_eq_cstr(MID(sl->effect, "identifier"), ident))
			MV1(sl->effect, "setIdentifier:", id, STR(ident));
		if (!mkd_panel_material_configure(sl->effect, sl->strength,
		                                   sl->contrast, mimg, pr.size,
		                                   sl->scale))
			fprintf(stderr,
			        "Panel: cannot configure panel material\n");
		else
			mkd_panel_material_set_scale(
				sl->effect, sl->scale > 1.0 ? 0.5 : 1.0);
	} else
		mkd_panel_material_resize(sl->effect, pr.size);
	apply_slot_noise(sl, pr, mimg);
	if (have_sh && tiles)
		sh = calc_shadow(tiles, NULL, &cg);
	for (t = 0; t < MKD_PANEL_BG_SHADOW_LAYERS; t++) {
		id tile = sl->shadow_layers[t];
		const struct mkd_panel_shadow_tile *st = &sh.tiles[t];
		const double *ts = tiles ? tiles->sizes[t] : NULL;
		CGRect crop;
		if (!have_sh || st->dest.w <= 0 || st->dest.h <= 0) {
			if (force || !MB(tile, "isHidden")) {
				layer_set_contents(tile, NULL);
				layer_set_hidden(tile, YES);
			}
			continue;
		}
		crop = CGRectMake(st->crop.x / ts[0],
		                  1.0 - (st->crop.y + st->crop.h) / ts[1],
		                  st->crop.w / ts[0], st->crop.h / ts[1]);
		if (force || MB(tile, "isHidden")) {
			layer_set_hidden(tile, NO);
			layer_set_contents(tile, tiles->tiles[t]);
			layer_set_scale(tile, sl->scale);
		}
		mkd_set_frame_if(tile, local_rect(wr, sl->base_frame,
		                                   st->dest.x, st->dest.y,
		                                   st->dest.w, st->dest.h));
		if (!CGRectEqualToRect(MRECT(tile, "contentsRect"), crop))
			MV1(tile, "setContentsRect:", CGRect, crop);
	}
	{
		int bchg = force || cg.borders != sl->current_borders;
		int op_hid = MB(sl->opaque_layer, "isHidden");

		apply_nine_slice(sl->frame_layer, pr,
		                 sl->frame_res_ok ? &sl->frame_res : NULL,
		                 cg.borders, sl->scale, 1, fb, swap, bchg);
		if ((!force && op_hid) || !sl->opaque_assets) {
			sl->opaque_dirty = 1;
			if (!sl->opaque_assets && force)
				apply_nine_slice(sl->opaque_layer, pr, NULL,
				                 cg.borders, sl->scale, 0,
				                 NULL, 1, 1);
		} else {
			apply_nine_slice(sl->opaque_layer, pr,
			                 sl->opaque_res_ok ? &sl->opaque_res :
			                                     NULL,
			                 cg.borders, sl->scale, 0, NULL,
			                 swap || sl->opaque_dirty, bchg);
			sl->opaque_dirty = 0;
		}
		if (force || !op_hid) {
			float op_a = MSG(float, sl->opaque_layer, "opacity");
			int op_anm = MSG1(id, sl->opaque_layer,
			                  "animationForKey:", id,
			                  (id)CFSTR("panelOpacity")) != nil;
			layer_set_hidden(sl->opaque_layer,
			                 op_a == 0.0f && !op_anm);
			if (sl->opaque_assets && op_a == 1.0f && !op_anm &&
			    MSG(float, sl->frame_layer, "opacity") == 0.0f)
				fx_set_gate(sl->effect, 1,
				            op_hides_fx(sl->opaque_layer));
		}
	}
	sl->pose = pose;
	sl->endpoint_kind = wk;
	sl->current_panel_rect = pr;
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
		    (MSG(CGFloat, mkd_at(wcopy, k), "backingScaleFactor") ==
		     pr->scale) != stretch)
			continue;
		if (wf)
			pcfg.floatingness = 1.0;
		else if (pr->fullscreen || pr->floating) {
			pcfg.floating = 0;
			pcfg.floatingness = 0.0;
		}
		ps = mkd_surface_lcfg(pcfg, pr->screen_frame, pr->fixed);
		if (ps.borders == tgt->borders &&
		    CGSizeEqualToSize(ps.frame.size, tgt->frame.size))
			return CGImageRetain(cand);
	}
	img = (stretch ? mkd_panel_stretch_mask : mkd_panel_mask)(
		dir, loc, tgt->borders, tgt->frame.size.width,
		tgt->frame.size.height, sc, eb, 256);
	if (!img && err_msg) {
		snprintf(msg, 320, "Cannot render panel blur mask: %s", eb);
		*err_msg = STR(msg);
	}
	return img;
}
struct mkd_panel_bg *
mkd_panel_bg_new(void)
{
	BG *s = calloc(1, sizeof(*s));
	if (!s)
		return NULL;
	s->windows = MC("NSMutableArray", "new");
	s->regions = MC("NSMutableArray", "new");
	return s;
}

void
mkd_panel_bg_free(struct mkd_panel_bg *s)
{
	if (!s)
		return;
	reset_bg(s);
	free(s->targets);
	free(s->base_frames);
	free(s->poses);
	free(s->theme_assets);
	free(s->opaque_dir);
	free(s->opaque_loc);
	free(s->mask_dir);
	free(s->mask_loc);
	mkd_assign(&s->windows, nil);
	mkd_assign(&s->regions, nil);
	free(s);
}

id
mkd_panel_bg_windows(struct mkd_panel_bg *s)
{
	return s ? s->windows : nil;
}

id
mkd_panel_bg_regions(struct mkd_panel_bg *s)
{
	return s ? s->regions : nil;
}

CGRect
mkd_panel_bg_base_frame(struct mkd_panel_bg *s, size_t i)
{
	return s && i < s->base_frame_count ? s->base_frames[i] : CGRectZero;
}

const CGRect *
mkd_panel_bg_base_frames(struct mkd_panel_bg *s, size_t *count_out)
{
	if (count_out)
		*count_out = s ? s->base_frame_count : 0;
	return s ? s->base_frames : NULL;
}

CGRect
mkd_panel_bg_panel_frame(struct mkd_panel_bg *s, size_t i)
{
	return s && i < s->slot_count ? s->slots[i].current_panel_rect :
	                                CGRectZero;
}

void
mkd_panel_bg_add_target(struct mkd_panel_bg *s, const SPT *tgt)
{
	size_t nx;
	SPT *g;
	if (!s || !tgt)
		return;
	if (s->target_count == s->target_cap) {
		nx = s->target_cap ? s->target_cap * 2 : 4;
		if (!(g = realloc(s->targets, nx * sizeof(*g))))
			return;
		s->targets = g;
		s->target_cap = nx;
	}
	s->targets[s->target_count++] = *tgt;
}

void
mkd_panel_bg_set_poses(struct mkd_panel_bg *s, const double *poses,
                        size_t count)
{
	double *g;
	if (!s)
		return;
	if (!poses || !count ||
	    (count > s->pose_cap &&
	     (!(g = realloc(s->poses, count * sizeof(*g))) ?
	              1 :
	              (s->poses = g, s->pose_cap = count, 0)))) {
		s->pose_count = 0;
		return;
	}
	memcpy(s->poses, poses, count * sizeof(*poses));
	s->pose_count = count;
}

id
mkd_panel_bg_content_in_panel(struct mkd_panel_bg *s, id panel)
{
	(void)s;
	return content_in_panel(panel);
}

static id
bg_coverage(id cfg)
{
	CFArrayRef a = mkd_background_coverage((CFDictionaryRef)cfg);
	return a ? mkd_ar((id)a) : nil;
}
static int
bg_opacity_mode(BG *s, id cfg, const char *assets)
{
	const char *want = assets ? assets : "";
	id mode = mkd_get(cfg, "opacityMode");
	if (!s->have_theme || !s->theme_assets ||
	    strcmp(s->theme_assets, want)) {
		free(s->theme_assets);
		s->theme_assets = strdup(want);
		s->theme_adaptive =
			mkd_panel_theme_read(assets).adaptiveTransparency;
		s->have_theme = s->theme_assets != NULL;
	}
	return mkd_panel_opacity_mode(
		mkd_kind(mode, "NSString") ? mkd_utf8(mode) : 0,
		s->theme_adaptive);
}
void
mkd_panel_bg_apply_appearance_full(struct mkd_panel_bg *s, id cfg, id cov,
                                    id idx, BOOL (^covered)(CGRect, uint64_t),
                                    BOOL anim)
{
	struct mkd_panel_appearance app = { MKD_PANEL_ADAPTIVE, 0, 0, 1, 0 };
	id layers, frl, opl, pc;
	int pcov, cflt;
	double ref, opt;
	unsigned long i, n;
	if (!s || !cfg || mkd_count(s->windows) != mkd_count(s->regions))
		return;
	app.mode = bg_opacity_mode(s, cfg, assets_cstr(cfg));
	cflt = mkd_flag(mkd_get(cfg, "floating"));
	pc = mkd_get(cfg, "panelCovered");
	pcov = mkd_flag(pc);
	ref = !pc && !covered && cov ? mkd_coverage_primary_height() : 0;
	for (i = 0, n = mkd_count(s->windows); i < n; i++) {
		Slot *sl = i < s->slot_count ? &s->slots[i] : NULL;
		CGRect reg;
		if (idx &&
		    !MSG1(BOOL, idx, "containsIndex:", unsigned long, i))
			continue;
		app.floating = cflt && !(i < s->target_count &&
		                         s->targets[i].fullscreen);
		reg = MRECT(mkd_at(s->regions, i), "rectValue");
		app.screenCovered =
			pc ? pcov :
			covered ?
			     covered(reg, i < s->target_count ?
			                          s->targets[i].space :
			                          0) :
			     mkd_windows_cover((CFArrayRef)cov, reg, ref);
		if (sl && sl->frame_layer && sl->opaque_layer) {
			frl = sl->frame_layer;
			opl = sl->opaque_layer;
		} else if (mkd_count((layers = panel_layers(
					       mkd_at(s->windows, i)))) <
		           MKD_PANEL_BG_SHADOW_LAYERS + 2)
			continue;
		else {
			frl = mkd_at(layers, MKD_PANEL_BG_SHADOW_LAYERS);
			opl = mkd_at(layers, MKD_PANEL_BG_SHADOW_LAYERS + 1);
		}
		opt = mkd_panel_appearance_resolve(app).opaque ? 1.0 : 0.0;
		if (opt > 0.0 && sl && sl->opaque_dirty) {
			if (!sl->opaque_assets && s->opaque_dir &&
			    s->opaque_loc) {
				char eb[256] = "";
				sl->opaque_assets = load_assets(
					s->opaque_dir, s->opaque_loc,
					&sl->opaque_dsf,
					sl->opaque_has_fsf ? &sl->opaque_fsf :
							     NULL,
					eb, sizeof(eb));
				sl->opaque_res_ok =
					sl->opaque_assets &&
					mkd_frame_assets_resolve(
						mkd_panel_assets_frame(
							sl->opaque_assets),
						mkd_panel_assets_side(
							sl->opaque_assets),
						&sl->opaque_res);
			}
			mkd_tx_begin();
			apply_nine_slice(
				opl, sl->current_panel_rect,
				sl->opaque_res_ok ? &sl->opaque_res : NULL,
				sl->current_borders, sl->scale, 0, NULL, 1, 1);
			mkd_tx_commit();
			sl->opaque_dirty = 0;
		}
		mkd_panel_bg_animate_opacity(frl, opl, opt, anim);
	}
}
void
mkd_panel_bg_apply_appearance(struct mkd_panel_bg *s, id cfg)
{
	mkd_panel_bg_apply_appearance_full(s, cfg, bg_coverage(cfg), nil,
	                                    NULL, YES);
}

BOOL
mkd_panel_bg_matches(const struct mkd_panel_bg *s, const SPT *tgts,
                     size_t count, id hosts)
{
	size_t i;
	if (!s || !count || s->slot_count != count ||
	    s->target_count != count || mkd_count(s->windows) != count ||
	    mkd_count(hosts) != count)
		return NO;
	for (i = 0; i < count; i++) {
		id scr = tgts[i].screen, pnl = mkd_at(hosts, i);
		CGFloat sc;
		if (!scr || !pnl || mkd_at(s->windows, i) != pnl ||
		    s->slots[i].fullscreen != (tgts[i].fullscreen != 0))
			return NO;
		if (!CGRectEqualToRect(s->slots[i].screen_frame,
		                       mkd_frame(scr)))
			return NO;
		sc = MSG(CGFloat, scr, "backingScaleFactor");
		if (sc <= 0)
			sc = 1.0;
		if (fabs(s->slots[i].scale - sc) > 1e-6)
			return NO;
	}
	return YES;
}

static CGRect
floating_envelope(CGRect fr, PC bcfg, CGRect sfr, PI fxm, int have_sh,
                  const ShA *tiles, SF *dsf, SF *fsf)
{
	static const int gaps[3] = { 0, 1, MKD_PANEL_FLOATING_GAP };
	int gap;
	for (gap = 0; gap < 3; gap++) {
		PC pc = bcfg;
		SF ts;
		pc.floatingness = (double)gaps[gap] / MKD_PANEL_FLOATING_GAP;
		ts = mkd_surface_lcfg(pc, sfr, fxm);
		fr = CGRectUnion(fr, shadow_frame(ts, have_sh, tiles));
		if (dsf && gap == 0)
			*dsf = ts;
		if (fsf && gap == 2)
			*fsf = ts;
	}
	return fr;
}

BOOL
mkd_panel_bg_update(struct mkd_panel_bg *s, id cfg, const SPT *tgts,
                    size_t count, id hosts, BOOL upd_app, id *error)
{
	id cov = upd_app ? bg_coverage(cfg) : nil,
	   sval = mkd_get(cfg, "shadow"), err_msg = nil, wcopy = nil,
	   nregs = nil;
	CGColorRef fb = CGColorRetain(
		MSG(CGColorRef, mkd_panel_bg_color(cfg), "CGColor"));
	struct mkd_blur blur = mkd_surface_blur(cfg);
	PC bcfg = mkd_surface_config(cfg);
	const char *assets = assets_cstr(cfg),
		   *loc = mkd_panel_bg_location(cfg);
	char odir[PATH_MAX], eb[256] = "", msg[320];
	ShA tiles = { 0 };
	PI fxm = mkd_panel_bg_fixed_margins(cfg, NULL);
	Slot *nslots = NULL;
	SPT *ntgts = NULL;
	CGRect *nbfr = NULL;
	double shared = bg_floatingness;
	int have_sh, have_op = 0, str,
		     integ = mkd_flag(mkd_get(cfg, "integrated"));
	size_t i;
	if (!s) {
		CGColorRelease(fb);
		return NO;
	}
	have_sh = (sval ? mkd_flag(sval) : 1) && assets &&
	          mkd_panel_shadow(assets, &tiles, eb, 256);
	s->have_theme = 0;
	if (bg_opacity_mode(s, cfg, assets) != 2 && assets) {
		snprintf(odir, PATH_MAX, "%s/solid", assets);
		have_op = access(odir, F_OK) == 0;
	}
	str = blur.strength < 0 ? 0 : blur.strength > 15 ? 15 : blur.strength;
	if (mkd_count(hosts) != count || (count && !tgts)) {
		fprintf(stderr,
		        "Panel: background hosts (%lu) do not match Space "
		        "targets (%zu)\n",
		        mkd_count(hosts), count);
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
		id scr = tgts[i].screen, pnl = mkd_at(wcopy, i);
		PC scfg = bcfg, cov_cfg = bcfg;
		SF sf, dsf, fsf;
		CGRect sfr, fr;
		CGFloat sc;
		int flt_d, is_anim, wf, stretch;
		double pose;
		const SF *fp;
		Slot *sl = &nslots[i];
		if (!scr || !pnl)
			DIE("Missing screen or panel host window");
		sfr = mkd_frame(scr);
		sc = MSG(CGFloat, scr, "backingScaleFactor");
		sc = sc <= 0 ? 1.0 : sc;
		pose = tgts[i].fullscreen ?
		               0.0 :
		               CLAMP01(i < s->pose_count ? s->poses[i] :
		                                           shared);
		flt_d = bcfg.floating && !tgts[i].fullscreen;
		is_anim = flt_d && integ;
		norm_cfg(&scfg, tgts[i].fullscreen != 0, integ, pose);
		sf = mkd_surface_lcfg(scfg, sfr, fxm);
		fr = shadow_frame(sf, have_sh, &tiles);
		dsf = fsf = sf;
		if (flt_d)
			fr = floating_envelope(fr, bcfg, sfr, fxm, have_sh,
			                       &tiles, is_anim ? &dsf : NULL,
			                       is_anim ? &fsf : NULL);
		nbfr[i] = fr;
		norm_cfg(&cov_cfg, tgts[i].fullscreen != 0, integ, 1.0);
		mkd_add(nregs,
		        mkd_rectval(mkd_coverage_region(
				mkd_surface_lcfg(cov_cfg, sfr, fxm).window,
				sfr, loc, 1)));
		sl->config = scfg;
		sl->fixed = fxm;
		sl->screen_frame = sfr;
		sl->base_frame = fr;
		sl->scale = sc;
		sl->floating = is_anim;
		sl->fullscreen = tgts[i].fullscreen != 0;
		sl->strength = str;
		sl->noise_strength = blur.noise;
		sl->contrast = blur.contrast;
		sl->pose = pose;
		sl->endpoint_kind = sl->noise_want_cached = sl->noise_masked =
			-1;
		sl->noise_dx = sl->noise_dy = -1.0;
		if (!assets)
			continue;
		stretch = MSG(CGFloat, pnl, "backingScaleFactor") == sc;
		fp = is_anim ? &fsf : NULL;
		if (!(sl->frame_assets =
		              load_assets(assets, loc, &dsf, fp, eb, 256))) {
			snprintf(msg, 320, "Cannot render panel artwork: %s",
			         eb);
			DIE(msg);
		}
		sl->frame_res_ok = mkd_frame_assets_resolve(
			mkd_panel_assets_frame(sl->frame_assets),
			mkd_panel_assets_side(sl->frame_assets),
			&sl->frame_res);
		sl->opaque_dsf = dsf;
		sl->opaque_fsf = fsf;
		sl->opaque_has_fsf = is_anim;
		sl->mask_stretch = stretch;
		wf = is_anim && pose > 1e-6;
		if (!(*(wf ? &sl->floating_mask : &sl->docked_mask) =
		              slot_mask(nslots, i, wcopy, assets, loc, stretch,
		                        sc, wf, wf ? &fsf : &dsf, &err_msg)))
			goto fail;
	}
	for (i = 0; i < count; i++) {
		id pnl = mkd_at(wcopy, i), art;
		CGRect fr = nbfr[i], cur, wfr;
		if (!(art = content_in_panel(pnl)) &&
		    !(art = ensure_artwork(pnl, fr)))
			DIE("Unsupported panel material contract");
		if (!mkd_space_bind(pnl, &tgts[i]))
			DIE("Native menu-Space assignment unavailable");
		cur = mkd_frame(pnl);
		wfr = fr;
		if (tgts[i].fullscreen && mkd_visible(pnl) &&
		    CGSizeEqualToSize(cur.size, fr.size) &&
		    fabs(cur.origin.x - fr.origin.x) < 1e-6)
			wfr.origin.y = cur.origin.y;
		if (!CGRectEqualToRect(cur, wfr))
			MV2(pnl, "setFrame:display:", CGRect, wfr, BOOL, NO);
		mkd_set_frame_if(art, mkd_bounds(MID(pnl, "contentView")));
	}
	if (count) {
		mkd_tx_begin();
		for (i = 0; i < count; i++)
			apply_slot_pose(NULL, &nslots[i], mkd_at(wcopy, i),
			                nslots[i].pose, &tiles, have_sh, fb,
			                1);
		mkd_tx_commit();
	}
	reset_bg(s);
	s->slots = nslots;
	s->slot_count = count;
	mkd_rel(s->windows);
	s->windows = wcopy;
	mkd_rel(s->regions);
	s->regions = nregs;
	free(s->targets);
	s->targets = ntgts;
	s->target_cap = s->target_count = count;
	free(s->base_frames);
	s->base_frames = nbfr;
	s->base_frame_count = count;
	s->shadow_tiles = tiles;
	s->have_shadow = have_sh;
	s->fallback_color = fb;
	free(s->opaque_dir);
	free(s->opaque_loc);
	free(s->mask_dir);
	free(s->mask_loc);
	s->opaque_dir = have_op ? strdup(odir) : NULL;
	s->opaque_loc = have_op && loc ? strdup(loc) : NULL;
	s->mask_dir = assets ? strdup(assets) : NULL;
	s->mask_loc = assets && loc ? strdup(loc) : NULL;
	if (upd_app)
		mkd_panel_bg_apply_appearance_full(s, cfg, cov, nil, NULL,
		                                   YES);
	return YES;
fail:
	release_slots(nslots, count);
	free(ntgts);
	free(nbfr);
	mkd_rel(wcopy);
	mkd_rel(nregs);
	CGColorRelease(fb);
	mkd_panel_shadow_release(&tiles);
	if (error)
		*error = err_msg;
	return NO;
}
CGRect
mkd_panel_bg_initial_frame(id cfg, id scr, BOOL fs)
{
	id sval = mkd_get(cfg, "shadow");
	PC bcfg = mkd_surface_config(cfg), scfg = bcfg;
	const char *assets = assets_cstr(cfg);
	PI fxm = mkd_panel_bg_fixed_margins(cfg, NULL);
	ShA tiles = { 0 };
	CGRect sfr = scr ? mkd_frame(scr) : CGRectZero, fr;
	SF sf;
	int have_sh, integ = mkd_flag(mkd_get(cfg, "integrated"));
	double pose = fs ? 0.0 : CLAMP01(bg_floatingness);
	char eb[256] = "";

	if (!scr)
		return CGRectZero;
	have_sh = (sval ? mkd_flag(sval) : 1) && assets &&
	          mkd_panel_shadow(assets, &tiles, eb, 256);
	norm_cfg(&scfg, fs != 0, integ, pose);
	sf = mkd_surface_lcfg(scfg, sfr, fxm);
	fr = shadow_frame(sf, have_sh, &tiles);
	if (bcfg.floating && !fs)
		fr = floating_envelope(fr, bcfg, sfr, fxm, have_sh, &tiles,
		                       NULL, NULL);
	mkd_panel_shadow_release(&tiles);
	return fr;
}

BOOL
mkd_panel_bg_update_poses(struct mkd_panel_bg *s, const double *poses,
                           size_t count)
{
	size_t i;
	int began = 0;
	if (!s || !poses || count != s->slot_count ||
	    count != mkd_count(s->windows))
		return NO;
	mkd_panel_bg_set_poses(s, poses, count);
	for (i = 0; i < count; i++) {
		double pose = s->slots[i].fullscreen ? 0.0 : CLAMP01(poses[i]);
		if (fabs(s->slots[i].pose - pose) < 1e-6 &&
		    s->slots[i].endpoint_kind >= 0)
			continue;
		if (!began) {
			mkd_tx_begin();
			began = 1;
		}
		apply_slot_pose(s, &s->slots[i], mkd_at(s->windows, i), pose,
		                &s->shadow_tiles, s->have_shadow,
		                s->fallback_color, 0);
	}
	if (began)
		mkd_tx_commit();
	return YES;
}

void
mkd_panel_bg_clear(struct mkd_panel_bg *s)
{
	unsigned long i, n;
	id view;
	if (!s)
		return;
	n = mkd_count(s->windows);
	reset_bg(s);
	for (i = 0; i < n; i++)
		if ((view = content_in_panel(mkd_at(s->windows, i))))
			MV(view, "removeFromSuperview");
	MV(s->windows, "removeAllObjects");
	MV(s->regions, "removeAllObjects");
	s->target_count = s->base_frame_count = 0;
}

double
mkd_panel_bg_panel_opacity(struct mkd_panel_bg *s)
{
	id l;
	return s && mkd_count(s->windows) &&
	                       mkd_count(s->windows) ==
	                               mkd_count(s->regions) &&
	                       mkd_count((l = panel_layers(
						   mkd_at(s->windows, 0)))) >=
	                               MKD_PANEL_BG_SHADOW_LAYERS + 2 ?
	               MSG(float, mkd_at(l, MKD_PANEL_BG_SHADOW_LAYERS + 1),
	                   "opacity") :
	               0.0;
}
