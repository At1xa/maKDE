/* Plasma artwork inside the panel host's windows, below its applets. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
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
#define NOISE_DIM 128
#define G mak4_get
#define CNT mak4_count
#define AT mak4_at
#define K mak4_kind
#define SHL MAK4_PANEL_BG_SHADOW_LAYERS
extern id const kCAGravityResize, kCAAnimationDiscrete, kCAFilterNearest;

enum {
	VIEW_FLEX_SIZE = 2 | 16,
	WINDOW_BELOW = -1,
	EFFECT_BEHIND_WINDOW = 0,
	EFFECT_STATE_ACTIVE = 1,
	FX_GATE_OPAQUE = 1,
	FX_GATE_HIDDEN = 2
};

struct transform3d {
	CGFloat m[16];
};

struct panel_bg_slot {
	struct mak4_panel_config config;
	struct mak4_panel_insets fixed;
	CGRect screen_frame, base_frame, current_panel_rect;
	CGFloat scale;
	int floating, fullscreen, strength, endpoint_kind, noise;
	struct mak4_contrast contrast;
	double pose;
	struct mak4_panel_assets *frame_assets, *opaque_assets;
	CGImageRef docked_mask, floating_mask;
};

struct bg_data {
	id windows, regions;
	struct mak4_space_target *targets;
	size_t target_count, target_cap, base_frame_count, pose_count,
		slot_count;
	CGRect *base_frames;
	double *poses;
	struct panel_bg_slot *slots;
	struct mak4_panel_shadow_assets shadow_tiles;
	int have_shadow, theme_adaptive, have_theme;
	CGColorRef fallback_color;
	char *theme_assets;
};

static BOOL bg_docked = NO;
static double bg_floatingness = 1.0;
static Class bg_class;
static ptrdiff_t bg_offset;
static char fx_gate_key, fx_noise_want_key, op_gen_key, fx_key, noise_key;
static unsigned long op_seq;

static struct bg_data *
bg_state(id self)
{
	return (struct bg_data *)((char *)self + bg_offset);
}
static struct transform3d
translate3d(CGFloat tx, CGFloat ty, CGFloat tz)
{
	return (struct transform3d){ { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, tx,
	                               ty, tz, 1 } };
}
static id
mk_layer(const char *cls)
{
	id l = MID(CLS(cls), "layer");
	return l ? (MV1(l, "setActions:", id, mak4_no_layer_actions()), l) : l;
}
static id
mk_view(const char *cls, CGRect r)
{
	return MSG1(id, MID(CLS(cls), "alloc"), "initWithFrame:", CGRect, r);
}
static id
wassoc_get(id obj, const void *key)
{
	id b = obj ? mak4_assoc(obj, key) : nil;
	return b ? mak4_ar(mak4_wbox_load((mak4_wbox)b)) : nil;
}
static void
wassoc_set(id obj, const void *key, id val)
{
	mak4_wbox b;
	if (obj && val && (b = mak4_wbox_new(val)))
		mak4_setassoc(obj, key, (id)b), CFRelease(b);
}
static void
set_frame(id obj, CGRect r)
{
	if (!CGRectEqualToRect(mak4_frame(obj), r))
		mak4_setframe(obj, r);
}
static void
set_scale(id layer, CGFloat scale)
{
	if (MSG(CGFloat, layer, "contentsScale") != scale)
		MV1(layer, "setContentsScale:", CGFloat, scale);
}
static void
set_hidden(id layer, BOOL hidden)
{
	if (MB(layer, "isHidden") != hidden)
		MV1(layer, "setHidden:", BOOL, hidden);
}
static void
set_contents(id layer, CGImageRef img)
{
	if (MID(layer, "contents") != (id)img)
		MV1(layer, "setContents:", CGImageRef, img);
}
static void
set_bg_color(id layer, CGColorRef col)
{
	if (MSG(CGColorRef, layer, "backgroundColor") != col)
		MV1(layer, "setBackgroundColor:", CGColorRef, col);
}
static void
normalize_slot_cfg(struct mak4_panel_config *cfg, int fullscreen,
                   int integrated, double pose)
{
	if (fullscreen)
		cfg->floating = 0, cfg->floatingness = 0.0;
	else if (integrated && cfg->floating)
		cfg->floatingness = pose;
}
void
mak4_panel_bg_set_docked(BOOL docked)
{
	bg_docked = docked;
}
double
mak4_panel_bg_floatingness(void)
{
	return bg_floatingness;
}
void
mak4_panel_bg_set_floatingness(double floatingness)
{
	bg_floatingness = floatingness;
}
static const char *
assets_cstr(id config)
{
	id v = G(config, "panelAssets");
	return K(v, "NSString") ? mak4_utf8(v) : NULL;
}
const char *
mak4_panel_bg_location(id config)
{
	id v = G(config, "location");
	return K(v, "NSString") && !strcmp(mak4_utf8(v), "bottom") ? "bottom" :
	                                                             "top";
}

id
mak4_panel_bg_color(id config)
{
	return mak4_surface_color(
		G(config, "background"),
		MSG4(id, CLS("NSColor"),
		     "colorWithSRGBRed:green:blue:alpha:", CGFloat, 0.16,
		     CGFloat, 0.18, CGFloat, 0.20, CGFloat, 1.0));
}

struct mak4_panel_insets
mak4_panel_bg_fixed_margins(id config, id *error)
{
	const char *path = assets_cstr(config);
	double m[4] = { 0 };
	char errbuf[256] = "";
	if (path &&
	    !mak4_panel_margins_err(path, mak4_panel_bg_location(config), m,
	                            errbuf, sizeof(errbuf))) {
		if (error)
			*error = STR(errbuf);
		return (struct mak4_panel_insets){ 0 };
	}
	return (struct mak4_panel_insets){ (int)lround(m[0]),
	                                   (int)lround(m[1]),
	                                   (int)lround(m[2]),
	                                   (int)lround(m[3]) };
}

id
mak4_panel_bg_presentation_config(id config, BOOL fullscreen)
{
	id resolved;
	if (fullscreen) {
		if (!mak4_flag(G(config, "floating")) &&
		    !G(config, "floatingness"))
			return config;
		resolved = mak4_ar(MID(config, "mutableCopy"));
		mak4_put(resolved, "floating", mak4_boolean(0));
		mak4_put(resolved, "floatingness", mak4_number(0.0));
		return resolved;
	}
	if (!mak4_flag(G(config, "integrated")) ||
	    !mak4_flag(G(config, "floating")))
		return config;
	resolved = mak4_ar(MID(config, "mutableCopy"));
	mak4_put(resolved, "floatingness", mak4_number(bg_floatingness));
	return resolved;
}

struct mak4_surface
mak4_panel_bg_surface(id config, id screen, BOOL fullscreen)
{
	CGRect frame = screen ? mak4_frame(screen) : CGRectZero;
	struct mak4_panel_config cfg = mak4_surface_config(config);
	normalize_slot_cfg(&cfg, fullscreen != 0,
	                   mak4_flag(G(config, "integrated")),
	                   bg_floatingness);
	return mak4_surface_lcfg(cfg, frame,
	                         mak4_panel_bg_fixed_margins(config, NULL));
}

CGRect
mak4_panel_bg_coverage_region(id config, id screen, BOOL fullscreen)
{
	struct mak4_surface s;
	CGRect frame;
	if (!screen)
		return CGRectZero;
	frame = mak4_frame(screen);
	if (mak4_flag(G(config, "integrated")) &&
	    mak4_flag(G(config, "floating")) && !fullscreen) {
		struct mak4_panel_config cfg = mak4_surface_config(config);
		cfg.floatingness = 1.0;
		s = mak4_surface_lcfg(
			cfg, frame, mak4_panel_bg_fixed_margins(config, NULL));
	} else {
		s = mak4_panel_bg_surface(config, screen, fullscreen);
	}
	return mak4_coverage_region(s.window, frame,
	                            mak4_panel_bg_location(config), 1);
}

static int
validate_slot_layout(struct mak4_panel_assets *assets,
                     const struct mak4_surface *s, char *errbuf, size_t errcap)
{
	struct mak4_frame_piece_rect parts[MAK4_FRAME_PARTS];
	return mak4_frame_assets_layout(
		       mak4_panel_assets_frame(assets),
		       mak4_panel_assets_side(assets), s->frame.size.width,
		       s->frame.size.height, s->borders, parts, NULL, NULL,
		       errbuf, errcap) != 0;
}

static int
validate_slot_assets(struct mak4_panel_assets *a,
                     const struct mak4_surface *docked,
                     const struct mak4_surface *floating, int is_animated,
                     char *errbuf, size_t errcap)
{
	return a && validate_slot_layout(a, docked, errbuf, errcap) &&
	       (!is_animated ||
	        validate_slot_layout(a, floating, errbuf, errcap));
}

static id
validate_assets_layout(const char *dir, const char *location,
                       const struct mak4_surface *s, CGFloat scale,
                       const char *kind)
{
	char errbuf[256] = "", msg[320];
	struct mak4_panel_assets *a;
	int ok;
	if (scale != 1.0 && scale != 2.0)
		return snprintf(msg, sizeof(msg),
		                "ERROR: %s: Invalid panel geometry\n", kind),
		       STR(msg);
	if (!(a = mak4_panel_assets_retain(dir, location, errbuf,
	                                   sizeof(errbuf))))
		return snprintf(msg, sizeof(msg), "ERROR: %s: %s\n", kind,
		                errbuf),
		       STR(msg);
	ok = validate_slot_layout(a, s, errbuf, sizeof(errbuf));
	mak4_panel_assets_release(a);
	return ok ? nil :
	            (snprintf(msg, sizeof(msg), "ERROR: %s: %s\n", kind,
	                      errbuf),
	             STR(msg));
}

id
mak4_panel_bg_validate(id config)
{
	const char *err = mak4_surface_validate(config), *loc, *assets;
	char opaque_dir[PATH_MAX], msgbuf[320];
	id margin_err = nil, msg, screens, screen;
	unsigned long i, n;
	int have_opaque;
	if (err)
		return STR(err);
	if (!(assets = assets_cstr(config)))
		return nil;
	mak4_panel_bg_fixed_margins(config, &margin_err);
	if (mak4_length(margin_err)) {
		snprintf(msgbuf, sizeof(msgbuf), "ERROR: panel: %s\n",
		         mak4_utf8(margin_err));
		return STR(msgbuf);
	}
	loc = mak4_panel_bg_location(config);
	snprintf(opaque_dir, sizeof(opaque_dir), "%s/solid", assets);
	have_opaque = access(opaque_dir, F_OK) == 0;
	screens = mak4_screens();
	for (i = 0, n = CNT(screens); i < n; i++) {
		BOOL fs;
		struct mak4_surface s;
		CGFloat scale;
		screen = AT(screens, i);
		fs = mak4_native_fullscreen(mak4_screen_display(screen)) != 0;
		s = mak4_panel_bg_surface(config, screen, fs);
		scale = MSG(CGFloat, screen, "backingScaleFactor");
		if ((msg = validate_assets_layout(assets, loc, &s, scale,
		                                  "panel")) ||
		    (have_opaque &&
		     (msg = validate_assets_layout(opaque_dir, loc, &s, scale,
		                                   "opaque panel"))))
			return msg;
	}
	return nil;
}

static void
animate_opacity(id layer, double target)
{
	double from;
	id pres, anim, tf;
	if (!layer || MSG(float, layer, "opacity") == (float)target)
		return;
	pres = MID(layer, "presentationLayer");
	from = MSG(float, pres ? pres : layer, "opacity");
	mak4_tx_begin();
	MV1(layer, "setOpacity:", float, (float)target);
	mak4_tx_commit();
	if (fabs(from - target) < 1e-6) {
		MV1(layer, "removeAnimationForKey:", id, STR("panelOpacity"));
		return;
	}
	anim = MSG1(id, CLS("CABasicAnimation"), "animationWithKeyPath:", id,
	            STR("opacity"));
	MV1(anim, "setFromValue:", id, mak4_number(from));
	MV1(anim, "setToValue:", id, mak4_number(target));
	MV1(anim, "setDuration:", double, MAK4_PANEL_LONG_DURATION / 1000.0);
	tf = MSG4(id, CLS("CAMediaTimingFunction"),
	          "functionWithControlPoints::::", float,
	          (float)mak4_panel_out_cubic[0], float,
	          (float)mak4_panel_out_cubic[1], float,
	          (float)mak4_panel_out_cubic[2], float,
	          (float)mak4_panel_out_cubic[3]);
	MV1(anim, "setTimingFunction:", id, tf);
	MV2(layer, "addAnimation:forKey:", id, anim, id, STR("panelOpacity"));
}

static CGImageRef
noise_tile_image(int strength)
{
	static int cached_str;
	static CGImageRef cached_img;
	uint32_t a[344], x[34], v;
	int32_t wd;
	struct timeval tv;
	CGContextRef ctx;
	unsigned char *px;
	int i, rn = 34;
	if (strength <= 0)
		return NULL;
	if (cached_img && cached_str == strength)
		return cached_img;
	if (!(ctx = mak4_frame_context(NOISE_DIM, NOISE_DIM)))
		return NULL;
	px = CGBitmapContextGetData(ctx);
	gettimeofday(&tv, NULL);
	wd = (int32_t)(tv.tv_usec / 1000);
	if (!wd)
		wd = 1;
	for (a[0] = (uint32_t)wd, i = 1; i < 31; i++) {
		wd = 16807 * (wd % 127773) - 2836 * (wd / 127773);
		a[i] = (uint32_t)(wd < 0 ? (wd += 2147483647) : wd);
	}
	for (; i < 344; i++)
		a[i] = i < 34 ? a[i - 31] : a[i - 31] + a[i - 3];
	memcpy(x, a + 310, sizeof(x));
	for (i = 0; i < NOISE_DIM * NOISE_DIM; i++) {
		uint8_t val;
		v = x[(rn - 31) % 34] + x[(rn - 3) % 34];
		x[rn++ % 34] = v;
		val = (uint8_t)((v >> 1) % (uint32_t)strength);
		px[i * 4 + 0] = px[i * 4 + 1] = px[i * 4 + 2] = px[i * 4 + 3] =
			val;
	}
	if (cached_img)
		CGImageRelease(cached_img);
	cached_img = CGBitmapContextCreateImage(ctx);
	cached_str = cached_img ? strength : 0;
	CGContextRelease(ctx);
	return cached_img;
}

static void
fx_sync_noise(id fx)
{
	id noise = wassoc_get(fx, &noise_key), gcur, wcur;
	unsigned flags;
	int want;
	if (!noise)
		return;
	gcur = mak4_assoc(fx, &fx_gate_key);
	flags = gcur ? MSG(unsigned int, gcur, "unsignedIntValue") : 0u;
	wcur = mak4_assoc(fx, &fx_noise_want_key);
	want = wcur ? MSG(int, wcur, "intValue") : 0;
	mak4_tx_begin();
	set_hidden(noise, (flags != 0u || !want) ? YES : NO);
	mak4_tx_commit();
}

static void
fx_set_gate(id fx, unsigned bit, int off)
{
	id cur;
	unsigned flags, next;
	if (!fx)
		return;
	cur = mak4_assoc(fx, &fx_gate_key);
	flags = cur ? MSG(unsigned int, cur, "unsignedIntValue") : 0u;
	next = off ? (flags | bit) : (flags & ~bit);
	if (cur && next == flags)
		return;
	mak4_setassoc(fx, &fx_gate_key, mak4_num_u(next));
	mak4_panel_material_set_enabled(fx, next == 0u);
	fx_sync_noise(fx);
}

void
mak4_panel_bg_animate_opacity(id translucent, id opaque, double target,
                              BOOL animate)
{
	int changed, has_opaque, animated;
	float visible;
	id hold, fx;
	unsigned long seq;
	if (!translucent || !opaque)
		return;
	seq = ++op_seq;
	mak4_setassoc(translucent, &op_gen_key, mak4_num_u(seq));
	fx = wassoc_get(translucent, &fx_key);
	has_opaque = MID(opaque, "contents") != nil ||
	             CNT(MID(opaque, "sublayers"));
	visible = (target == 1.0 && has_opaque) ? 0.0f : 1.0f;
	if (!animate) {
		mak4_tx_begin();
		MV1(opaque, "setOpacity:", float, (float)target);
		MV1(translucent, "setOpacity:", float, visible);
		if (has_opaque && target > 0.0)
			set_hidden(opaque, NO);
		else if (target == 0.0)
			set_hidden(opaque, YES);
		MV1(opaque, "removeAnimationForKey:", id, STR("panelOpacity"));
		MV1(translucent, "removeAnimationForKey:", id,
		    STR("translucentVisibility"));
		mak4_tx_commit();
		fx_set_gate(fx, FX_GATE_OPAQUE, visible == 0.0f);
		return;
	}
	if (visible != 0.0f)
		fx_set_gate(fx, FX_GATE_OPAQUE, 0);
	if (has_opaque && target > 0.0)
		set_hidden(opaque, NO);
	changed = MSG(float, opaque, "opacity") != (float)target;
	animate_opacity(opaque, target);
	animated = MSG1(id, opaque, "animationForKey:", id,
	                STR("panelOpacity")) != nil;
	if (visible == 0.0f && !animated)
		fx_set_gate(fx, FX_GATE_OPAQUE, 1);
	if (!animated && target == 0.0 &&
	    MSG(float, opaque, "opacity") == 0.0f)
		set_hidden(opaque, YES);
	if (animated && (visible == 0.0f || target == 0.0)) {
		struct mak4_weak *tw = mak4_weak_new(translucent);
		struct mak4_weak *ow = mak4_weak_new(opaque);
		int disable_fx = visible == 0.0f;
		dispatch_after(
			dispatch_time(DISPATCH_TIME_NOW,
			              (int64_t)MAK4_PANEL_LONG_DURATION *
			                      NSEC_PER_MSEC),
			dispatch_get_main_queue(), ^{
			  id tr = mak4_weak_load(tw), op = mak4_weak_load(ow);
			  id cn = tr ? mak4_assoc(tr, &op_gen_key) : nil;
			  mak4_weak_release(tw);
			  mak4_weak_release(ow);
			  if (tr && cn &&
			      MSG(unsigned long, cn, "unsignedLongValue") ==
			              seq) {
				  if (disable_fx) {
					  fx_set_gate(wassoc_get(tr, &fx_key),
					              FX_GATE_OPAQUE, 1);
				  } else if (op &&
				             MSG(float, op, "opacity") ==
				                     0.0f &&
				             !MSG1(id, op, "animationForKey:",
				                   id, STR("panelOpacity"))) {
					  mak4_tx_begin();
					  set_hidden(op, YES);
					  mak4_tx_commit();
				  }
			  }
			  mak4_rel(tr);
			  mak4_rel(op);
			});
	}
	if (!changed && MSG(float, translucent, "opacity") == visible)
		return;
	mak4_tx_begin();
	MV1(translucent, "setOpacity:", float, visible);
	MV1(translucent, "removeAnimationForKey:", id,
	    STR("translucentVisibility"));
	if (visible == 0.0f && animated) {
		id v[2] = { mak4_integer(1), mak4_integer(0) },
		   t[2] = { mak4_integer(0), mak4_integer(1) };
		hold = MSG1(id, CLS("CAKeyframeAnimation"),
		            "animationWithKeyPath:", id, STR("opacity"));
		MV1(hold, "setValues:", id,
		    MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *,
		         v, unsigned long, 2));
		MV1(hold, "setKeyTimes:", id,
		    MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *,
		         t, unsigned long, 2));
		MV1(hold, "setCalculationMode:", id, kCAAnimationDiscrete);
		MV1(hold, "setDuration:", double,
		    MAK4_PANEL_LONG_DURATION / 1000.0);
		MV2(translucent, "addAnimation:forKey:", id, hold, id,
		    STR("translucentVisibility"));
	}
	mak4_tx_commit();
}

static void
release_slot(struct panel_bg_slot *s)
{
	if (!s)
		return;
	mak4_panel_assets_release(s->frame_assets);
	mak4_panel_assets_release(s->opaque_assets);
	if (s->docked_mask)
		CGImageRelease(s->docked_mask);
	if (s->floating_mask)
		CGImageRelease(s->floating_mask);
	memset(s, 0, sizeof(*s)), s->endpoint_kind = -1;
}
static void
release_slots(struct bg_data *s)
{
	size_t i;
	for (i = 0; i < s->slot_count; i++)
		release_slot(&s->slots[i]);
	free(s->slots), s->slots = NULL, s->slot_count = 0;
}
static id
content_in_panel(id panel)
{
	id subs = panel ? MID(MID(panel, "contentView"), "subviews") : nil,
	   view, ident;
	unsigned long i, n = CNT(subs);
	for (i = 0; i < n; i++)
		if (view = AT(subs, i), ident = MID(view, "identifier"),
		    K(ident, "NSString") &&
		            !strcmp(mak4_utf8(ident), "mak4.panel-artwork"))
			return view;
	return nil;
}
void
mak4_panel_bg_set_visible(id panel, BOOL visible)
{
	id art, subs, fx;
	subs = (art = content_in_panel(panel)) ? MID(art, "subviews") : nil;
	if (CNT(subs) && K((fx = AT(subs, 0)), "NSVisualEffectView"))
		fx_set_gate(fx, FX_GATE_HIDDEN, !visible);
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
	return CGRectMake(CGRectGetMinX(w) - CGRectGetMinX(f) + x,
	                  CGRectGetMaxY(w) - CGRectGetMinY(f) - y - rh, rw,
	                  rh);
}
static void
shadow_inputs(const struct mak4_panel_shadow_assets *tiles,
              struct mak4_panel_size sizes[8], struct mak4_panel_insets *hints)
{
	int t;
	*hints =
		(struct mak4_panel_insets){ tiles->hints[0], tiles->hints[1],
		                            tiles->hints[2], tiles->hints[3] };
	for (t = 0; t < 8; t++)
		sizes[t] = (struct mak4_panel_size){ tiles->sizes[t][0],
		                                     tiles->sizes[t][1] };
}
static CGRect
shadow_frame(struct mak4_surface s, int have_shadow,
             const struct mak4_panel_shadow_assets *tiles)
{
	struct mak4_panel_shadow shadow = { 0 };
	struct mak4_panel_insets p;
	if (have_shadow) {
		struct mak4_panel_size sizes[8];
		struct mak4_panel_insets hints;
		shadow_inputs(tiles, sizes, &hints);
		shadow = mak4_panel_shadow_layout(s.geometry, sizes, hints);
	}
	p = shadow.padding;
	return CGRectMake(CGRectGetMinX(s.window) - p.left,
	                  CGRectGetMinY(s.window) - p.bottom,
	                  s.window.size.width + p.left + p.right,
	                  s.window.size.height + p.top + p.bottom);
}
static id
mk_replicator(id *ry_out, id *tile_out, int nearest)
{
	id rx = mk_layer("CAReplicatorLayer"),
	   ry = mk_layer("CAReplicatorLayer"), tile = mk_layer("CALayer");
	MV1(tile, "setContentsGravity:", id, kCAGravityResize);
	MV1(tile, "setEdgeAntialiasingMask:", unsigned int, 0);
	if (nearest)
		MV1(tile, "setMinificationFilter:", id, kCAFilterNearest),
			MV1(tile, "setMagnificationFilter:", id,
			    kCAFilterNearest);
	MV1(ry, "addSublayer:", id, tile), MV1(rx, "addSublayer:", id, ry);
	if (ry_out)
		*ry_out = ry;
	if (tile_out)
		*tile_out = tile;
	return rx;
}
static void
cfg_replicator(id rx, id ry, id tile, CGRect bounds, CGRect tile_frame,
               double dx, double dy, long nx, long ny, CGImageRef img,
               CGFloat scale)
{
	nx = nx < 1 ? 1 : nx, ny = ny < 1 ? 1 : ny;
	set_frame(rx, bounds);
	if (ML(rx, "instanceCount") != nx)
		MV1(rx, "setInstanceCount:", long, nx);
	MV1(rx, "setInstanceTransform:", struct transform3d,
	    translate3d(dx, 0, 0));
	set_frame(ry, bounds);
	if (ML(ry, "instanceCount") != ny)
		MV1(ry, "setInstanceCount:", long, ny);
	MV1(ry, "setInstanceTransform:", struct transform3d,
	    translate3d(0, dy, 0));
	set_frame(tile, tile_frame), set_contents(tile, img),
		set_scale(tile, scale);
}

static id
ensure_artwork(id panel, CGRect frame)
{
	id view = mk_view("NSView", CGRectMake(0, 0, frame.size.width,
	                                       frame.size.height));
	id fx = mk_view("NSVisualEffectView", CGRectZero);
	id noise = mk_view("NSView", CGRectZero);
	id overlay = mk_view("NSView", mak4_bounds(view));
	id sublayers, layer, nl;
	int t;
	if (!mak4_panel_material_install(fx))
		return CFRelease(overlay), CFRelease(noise), CFRelease(fx),
		       CFRelease(view), nil;
	MV1(fx, "setWantsLayer:", BOOL, YES);
	MV1(view, "setIdentifier:", id, STR("mak4.panel-artwork"));
	MV1(view, "setAutoresizingMask:", unsigned long, VIEW_FLEX_SIZE);
	MV1(overlay, "setAutoresizingMask:", unsigned long, VIEW_FLEX_SIZE);
	MV1(fx, "setBlendingMode:", long, EFFECT_BEHIND_WINDOW);
	MV1(fx, "setState:", long, EFFECT_STATE_ACTIVE);
	MV1(noise, "setWantsLayer:", BOOL, YES);
	MV1(noise, "setHidden:", BOOL, YES);
	nl = MID(noise, "layer");
	MV1(nl, "setActions:", id, mak4_no_layer_actions());
	MV1(nl, "setMasksToBounds:", BOOL, YES);
	MV1(nl, "addSublayer:", id, mk_replicator(NULL, NULL, 1));
	wassoc_set(fx, &noise_key, noise);
	MV1(overlay, "setWantsLayer:", BOOL, YES);
	sublayers = MC("NSMutableArray", "new");
	for (t = 0; t < SHL + 2; t++) {
		layer = t < SHL ? mk_layer("CALayer") :
		                  MID(CLS("CALayer"), "layer");
		if (t == SHL + 1)
			MV1(layer, "setOpacity:", float, 0.0f);
		mak4_add(sublayers, layer);
	}
	MV1(MID(overlay, "layer"), "setSublayers:", id, sublayers);
	wassoc_set(AT(sublayers, SHL), &fx_key, fx);
	CFRelease(sublayers);
	MV1(view, "addSubview:", id, fx);
	MV1(view, "addSubview:", id, noise);
	MV1(view, "addSubview:", id, overlay);
	MSG3(void, MID(panel, "contentView"),
	     "addSubview:positioned:relativeTo:", id, view, long, WINDOW_BELOW,
	     id, nil);
	CFRelease(overlay), CFRelease(noise), CFRelease(fx);
	return mak4_ar(view);
}

static id
ensure_piece_sublayers(id parent)
{
	id subs = MID(parent, "sublayers"), sub;
	int i;
	if (CNT(subs) == MAK4_FRAME_PARTS)
		return subs;
	subs = MSG1(id, CLS("NSMutableArray"),
	            "arrayWithCapacity:", unsigned long, MAK4_FRAME_PARTS);
	for (i = 0; i < MAK4_FRAME_PARTS; i++) {
		sub = mk_layer("CALayer");
		MV1(sub, "setContentsGravity:", id, kCAGravityResize);
		MV1(sub, "setEdgeAntialiasingMask:", unsigned int, 0);
		mak4_add(subs, sub);
	}
	MV1(parent, "setSublayers:", id, subs);
	return subs;
}

static void
clear_piece_layer(id layer, int contents, int bg, int subs)
{
	if (contents && MID(layer, "contents"))
		MV1(layer, "setContents:", id, nil);
	if (bg)
		set_bg_color(layer, NULL);
	if (subs && CNT(MID(layer, "sublayers")))
		MV1(layer, "setSublayers:", id, nil);
	if (subs && MB(layer, "masksToBounds"))
		MV1(layer, "setMasksToBounds:", BOOL, NO);
}

static void
configure_piece_layer(id layer, const struct mak4_frame_piece_rect *pr,
                      double panel_height, CGFloat scale, int update_contents)
{
	const struct mak4_frame_piece *p = pr->piece;
	if (!p || pr->w <= 0.0 || pr->h <= 0.0) {
		set_hidden(layer, YES);
		if (update_contents)
			clear_piece_layer(layer, 1, 1, 1);
		return;
	}
	set_hidden(layer, NO);
	set_frame(layer, CGRectMake(pr->x, panel_height - pr->y - pr->h, pr->w,
	                            pr->h));
	if (p->solid) {
		if (update_contents ||
		    !MSG(CGColorRef, layer, "backgroundColor")) {
			CGColorRef col =
				CGColorCreateSRGB(p->rgba[0], p->rgba[1],
				                  p->rgba[2], p->rgba[3]);
			clear_piece_layer(layer, 1, 0, 1);
			MV1(layer, "setBackgroundColor:", CGColorRef, col);
			CGColorRelease(col);
		}
		return;
	}
	if (p->tile && p->w > 0.0 && p->h > 0.0) {
		id subs, rsubs, rx, ry, tile, arr;
		CGRect bounds = CGRectMake(0, 0, pr->w, pr->h);
		CGRect tframe = CGRectMake(0, pr->h - p->h, p->w, p->h);
		if (update_contents)
			clear_piece_layer(layer, 1, 1, 0);
		if (!MB(layer, "masksToBounds"))
			MV1(layer, "setMasksToBounds:", BOOL, YES);
		subs = MID(layer, "sublayers");
		rx = CNT(subs) ? AT(subs, 0) : nil;
		rsubs = rx ? MID(rx, "sublayers") : nil;
		ry = CNT(rsubs) ? AT(rsubs, 0) : nil;
		if (!K(rx, "CAReplicatorLayer") ||
		    !K(ry, "CAReplicatorLayer") ||
		    CNT(MID(ry, "sublayers")) != 1) {
			rx = mk_replicator(&ry, &tile, 0);
			arr = MSG2(id, CLS("NSArray"),
			           "arrayWithObjects:count:", id *, &rx,
			           unsigned long, 1);
			MV1(layer, "setSublayers:", id, arr);
		} else {
			tile = AT(MID(ry, "sublayers"), 0);
		}
		cfg_replicator(rx, ry, tile, bounds, tframe, p->w, -p->h,
		               (long)ceil(pr->w / p->w),
		               (long)ceil(pr->h / p->h), p->image, scale);
		return;
	}
	if (update_contents || MID(layer, "contents") != (id)p->image) {
		clear_piece_layer(layer, 0, 1, 1);
		set_contents(layer, p->image);
		set_scale(layer, scale);
	}
}

static void
apply_nine_slice(id host_layer, CGRect panel_rect,
                 struct mak4_panel_assets *assets, unsigned borders,
                 CGFloat scale, int with_bg, CGColorRef fallback_color,
                 int update_contents)
{
	const struct mak4_frame_assets *fa = mak4_panel_assets_frame(assets);
	const char *side = mak4_panel_assets_side(assets);
	struct mak4_frame_piece_rect parts[MAK4_FRAME_PARTS],
		mask_parts[MAK4_FRAME_PARTS];
	int composed = 0, i;
	double w = panel_rect.size.width, h = panel_rect.size.height;
	id subs, center_layer;
	set_frame(host_layer, panel_rect);
	set_scale(host_layer, scale);
	if (MID(host_layer, "contents"))
		MV1(host_layer, "setContents:", id, nil);
	if (!fa || !side || w <= 0.0 || h <= 0.0 ||
	    !mak4_frame_assets_layout(fa, side, w, h, borders, parts,
	                              &composed, mask_parts, NULL, 0)) {
		if (CNT(MID(host_layer, "sublayers")))
			MV1(host_layer, "setSublayers:", id, nil);
		set_bg_color(host_layer, with_bg ? fallback_color : NULL);
		return;
	}
	set_bg_color(host_layer, NULL);
	subs = ensure_piece_sublayers(host_layer);
	for (i = 0; i < MAK4_FRAME_PARTS; i++)
		configure_piece_layer(AT(subs, i), &parts[i], h, scale,
		                      update_contents);
	center_layer = AT(subs, MAK4_FRAME_CENTER);
	if (composed) {
		id mask_root = MID(center_layer, "mask"), mask_subs;
		if (!mask_root) {
			mask_root = mk_layer("CALayer");
			MV1(center_layer, "setMask:", id, mask_root);
		}
		set_frame(mask_root, CGRectMake(0, 0, w, h));
		set_scale(mask_root, scale);
		mask_subs = ensure_piece_sublayers(mask_root);
		for (i = 0; i < MAK4_FRAME_PARTS; i++)
			configure_piece_layer(AT(mask_subs, i), &mask_parts[i],
			                      h, scale, update_contents);
	} else if (MID(center_layer, "mask")) {
		MV1(center_layer, "setMask:", id, nil);
	}
}

static void
apply_slot_noise(id effect, id noise, const struct panel_bg_slot *slot,
                 CGRect panel_rect, CGImageRef mask_img, unsigned borders,
                 int want_kind)
{
	int want_noise =
		slot->scale > 1.0 && slot->noise > 0 && slot->strength > 0;
	int need_mask = mask_img &&
	                (want_kind ||
	                 (borders & (MAK4_BORDER_LEFT | MAK4_BORDER_RIGHT))) &&
	                !(CGImageGetWidth(mask_img) == 1 &&
	                  CGImageGetHeight(mask_img) == 1);
	id nl, nmask, nsubs, rx, rsubs, ry, tsubs, tile;
	CGRect fr;
	mak4_setassoc(effect, &fx_noise_want_key, mak4_integer(want_noise));
	if (!noise)
		return;
	set_frame(noise, panel_rect);
	nl = MID(noise, "layer");
	fr = CGRectMake(0, 0, panel_rect.size.width, panel_rect.size.height);
	nmask = nl ? MID(nl, "mask") : nil;
	if (!need_mask) {
		if (nl && nmask)
			MV1(nl, "setMask:", id, nil);
		if (nl && !MB(nl, "masksToBounds"))
			MV1(nl, "setMasksToBounds:", BOOL, YES);
	} else if (nl) {
		CGRect ctr = CGRectMake(0, 0, 1, 1);
		double mw = (double)CGImageGetWidth(mask_img);
		if (!nmask)
			MV1(nl, "setMask:", id, (nmask = mk_layer("CALayer")));
		if (mw < lround(panel_rect.size.width * slot->scale) && mw > 2)
			ctr = CGRectMake(((mw - 2.0) / 2.0) / mw, 0, 2.0 / mw,
			                 1.0);
		set_contents(nmask, mask_img);
		set_scale(nmask, slot->scale);
		if (!CGRectEqualToRect(MRECT(nmask, "contentsCenter"), ctr))
			MV1(nmask, "setContentsCenter:", CGRect, ctr);
		set_frame(nmask, fr);
	}
	if (want_noise && nl && CNT((nsubs = MID(nl, "sublayers")))) {
		rx = AT(nsubs, 0);
		rsubs = rx ? MID(rx, "sublayers") : nil;
		ry = CNT(rsubs) ? AT(rsubs, 0) : nil;
		tsubs = ry ? MID(ry, "sublayers") : nil;
		tile = CNT(tsubs) ? AT(tsubs, 0) : nil;
		if (rx && ry && tile) {
			double tp = (double)NOISE_DIM / slot->scale;
			cfg_replicator(
				rx, ry, tile, fr, CGRectMake(0, 0, tp, tp), tp,
				tp, (long)ceil(panel_rect.size.width / tp),
				(long)ceil(panel_rect.size.height / tp),
				noise_tile_image(slot->noise), slot->scale);
		}
	}
	fx_sync_noise(effect);
}

static void
apply_slot_pose(struct panel_bg_slot *slot, id panel, double pose,
                const struct mak4_panel_shadow_assets *tiles, int have_shadow,
                CGColorRef fallback_color, int force)
{
	struct mak4_panel_config cfg;
	struct mak4_panel_rect display;
	struct mak4_panel_continuous cg;
	struct mak4_panel_shadow shadow = { 0 };
	CGRect w_rect, panel_rect;
	id artwork, subs, effect, noise, layers, frame_layer, opaque_layer;
	int want_kind, swap_endpoint, t;
	CGImageRef mask_img;
	if (!slot || !panel || !(artwork = content_in_panel(panel)) ||
	    CNT((subs = MID(artwork, "subviews"))) < 2)
		return;
	effect = AT(subs, 0);
	noise = CNT(subs) >= 3 ? AT(subs, 1) : nil;
	layers = MID(MID(AT(subs, CNT(subs) - 1), "layer"), "sublayers");
	if (!K(effect, "NSVisualEffectView") || CNT(layers) < SHL + 2)
		return;
	frame_layer = AT(layers, SHL);
	opaque_layer = AT(layers, SHL + 1);
	cfg = slot->config;
	pose = slot->fullscreen ? 0.0 : CLAMP01(pose);
	normalize_slot_cfg(&cfg, slot->fullscreen, slot->floating, pose);
	display = (struct mak4_panel_rect){
		(int)lround(CGRectGetMinX(slot->screen_frame)), 0,
		(int)lround(slot->screen_frame.size.width),
		(int)lround(slot->screen_frame.size.height)
	};
	cg = mak4_panel_layout_continuous(cfg, display, display.w, slot->fixed,
	                                  0);
	w_rect = CGRectMake(cg.window.x,
	                    CGRectGetMaxY(slot->screen_frame) - cg.window.y -
	                            cg.window.h,
	                    cg.window.w, cg.window.h);
	panel_rect = local_rect(w_rect, slot->base_frame, cg.frame.x,
	                        cg.frame.y, cg.frame.w, cg.frame.h);
	want_kind = slot->floating && !slot->fullscreen && pose > 1e-6;
	swap_endpoint = force || want_kind != slot->endpoint_kind;
	mask_img = want_kind ? slot->floating_mask : slot->docked_mask;
	set_frame(effect, panel_rect);
	if (swap_endpoint) {
		char ident[128];
		int ce = slot->contrast.enabled != 0;
		snprintf(
			ident, sizeof(ident), "%d/%d/%ld/%ld/%ld/%d/%p",
			slot->strength, ce,
			lround(ce ? slot->contrast.contrast * 1000.0 : 1000.0),
			lround(ce ? slot->contrast.intensity * 1000.0 :
			            1000.0),
			lround(ce ? slot->contrast.saturation * 1000.0 :
			            1000.0),
			want_kind, (const void *)mask_img);
		MV1(effect, "setIdentifier:", id, STR(ident));
		if (!mak4_panel_material_configure(
			    effect, slot->strength, slot->contrast, mask_img,
			    panel_rect.size, slot->scale))
			fprintf(stderr,
			        "Panel: cannot configure panel material\n");
		else
			mak4_panel_material_set_scale(
				effect, slot->scale > 1.0 ? 0.5 : 1.0);
	} else {
		mak4_panel_material_resize(effect, panel_rect.size);
	}
	apply_slot_noise(effect, noise, slot, panel_rect, mask_img, cg.borders,
	                 want_kind);
	if (have_shadow && tiles) {
		struct mak4_panel_size sizes[8];
		struct mak4_panel_insets hints;
		shadow_inputs(tiles, sizes, &hints);
		shadow = mak4_panel_shadow_layout_continuous(cg, sizes, hints);
	}
	for (t = 0; t < SHL; t++) {
		id tile = AT(layers, t);
		struct mak4_panel_shadow_tile st = shadow.tiles[t];
		double tw, th;
		CGRect dest, crop;
		if (!have_shadow || !(st.dest.w > 0 && st.dest.h > 0)) {
			if (MID(tile, "contents"))
				MV1(tile, "setContents:", id, nil);
			set_hidden(tile, YES);
			continue;
		}
		tw = tiles->sizes[t][0], th = tiles->sizes[t][1];
		dest = local_rect(w_rect, slot->base_frame, st.dest.x,
		                  st.dest.y, st.dest.w, st.dest.h);
		crop = CGRectMake(st.crop.x / tw,
		                  1.0 - (st.crop.y + st.crop.h) / th,
		                  st.crop.w / tw, st.crop.h / th);
		set_hidden(tile, NO);
		set_frame(tile, dest);
		set_contents(tile, tiles->tiles[t]);
		if (!CGRectEqualToRect(MRECT(tile, "contentsRect"), crop))
			MV1(tile, "setContentsRect:", CGRect, crop);
		if (!mak4_eq(MID(tile, "contentsGravity"), kCAGravityResize))
			MV1(tile, "setContentsGravity:", id, kCAGravityResize);
		set_scale(tile, slot->scale);
	}
	apply_nine_slice(frame_layer, panel_rect, slot->frame_assets,
	                 cg.borders, slot->scale, 1, fallback_color,
	                 swap_endpoint);
	apply_nine_slice(opaque_layer, panel_rect, slot->opaque_assets,
	                 cg.borders, slot->scale, 0, NULL, swap_endpoint);
	set_hidden(opaque_layer,
	           MSG(float, opaque_layer, "opacity") == 0.0f &&
	                   !MSG1(id, opaque_layer, "animationForKey:", id,
	                         STR("panelOpacity")));
	slot->pose = pose;
	slot->endpoint_kind = want_kind;
	slot->current_panel_rect = panel_rect;
}

static CGImageRef
slot_mask(const struct panel_bg_slot *slots, size_t count, id windows_copy,
          const char *dir, const char *loc, int stretch, CGFloat scale,
          int want_floating, const struct mak4_surface *target, id *err_msg)
{
	char errbuf[256] = "", msg[320];
	CGImageRef img;
	size_t k;
	for (k = 0; k < count; k++) {
		const struct panel_bg_slot *prev = &slots[k];
		struct mak4_panel_config pcfg = prev->config;
		struct mak4_surface ps;
		CGImageRef cand = want_floating ? prev->floating_mask :
		                                  prev->docked_mask;
		if (!cand || prev->scale != scale ||
		    (MSG(CGFloat, AT(windows_copy, k), "backingScaleFactor") ==
		     prev->scale) != stretch)
			continue;
		if (want_floating) {
			pcfg.floatingness = 1.0;
		} else if (prev->fullscreen || prev->floating) {
			pcfg.floating = 0;
			pcfg.floatingness = 0.0;
		}
		ps = mak4_surface_lcfg(pcfg, prev->screen_frame, prev->fixed);
		if (ps.borders == target->borders &&
		    ps.frame.size.width == target->frame.size.width &&
		    ps.frame.size.height == target->frame.size.height)
			return CGImageRetain(cand);
	}
	img = (stretch ? mak4_panel_stretch_mask : mak4_panel_mask)(
		dir, loc, target->borders, target->frame.size.width,
		target->frame.size.height, scale, errbuf, sizeof(errbuf));
	if (!img && err_msg) {
		snprintf(msg, sizeof(msg), "Cannot render panel blur mask: %s",
		         errbuf);
		*err_msg = STR(msg);
	}
	return img;
}

static id
bg_init(id self, SEL cmd)
{
	struct bg_data *s;
	if (!(self = MSUPER(id, self, objc_getClass("NSObject"), cmd)))
		return nil;
	s = bg_state(self), s->windows = MC("NSMutableArray", "new"),
	s->regions = MC("NSMutableArray", "new");
	return self;
}
static void
bg_dealloc(id self, SEL cmd)
{
	struct bg_data *s = bg_state(self);
	release_slots(s), mak4_panel_shadow_release(&s->shadow_tiles);
	if (s->fallback_color)
		CGColorRelease(s->fallback_color), s->fallback_color = NULL;
	free(s->targets), free(s->base_frames), free(s->poses),
		free(s->theme_assets);
	mak4_assign(&s->windows, nil), mak4_assign(&s->regions, nil);
	MSUPER(void, self, objc_getClass("NSObject"), cmd);
}
static id
bg_windows(id self, SEL cmd)
{
	return (void)cmd, bg_state(self)->windows;
}
static id
bg_regions(id self, SEL cmd)
{
	return (void)cmd, bg_state(self)->regions;
}
static size_t
bg_target_count(id self, SEL cmd)
{
	return (void)cmd, bg_state(self)->target_count;
}
static const struct mak4_space_target *
bg_space_targets(id self, SEL cmd)
{
	return (void)cmd, bg_state(self)->targets;
}
static CGRect
bg_base_frame_at(id self, SEL cmd, size_t index)
{
	struct bg_data *s = bg_state(self);
	return (void)cmd, index < s->base_frame_count ? s->base_frames[index] :
	                                                CGRectZero;
}
static CGRect
bg_panel_frame_at(id self, SEL cmd, size_t index)
{
	struct bg_data *s = bg_state(self);
	return (void)cmd, index < s->slot_count ?
	                          s->slots[index].current_panel_rect :
	                          CGRectZero;
}
static void
bg_add_target(id self, SEL cmd, const struct mak4_space_target *target)
{
	struct bg_data *s = bg_state(self);
	if ((void)cmd, !target)
		return;
	if (s->target_count == s->target_cap) {
		size_t next = s->target_cap ? s->target_cap * 2 : 4;
		struct mak4_space_target *grown =
			realloc(s->targets, next * sizeof(*s->targets));
		if (!grown)
			return;
		s->targets = grown, s->target_cap = next;
	}
	s->targets[s->target_count++] = *target;
}
static void
bg_set_poses(id self, SEL cmd, const double *poses, size_t count)
{
	struct bg_data *s = bg_state(self);
	size_t i;
	(void)cmd, free(s->poses), s->poses = NULL, s->pose_count = 0;
	if (!poses || !count ||
	    !(s->poses = malloc(count * sizeof(*s->poses))))
		return;
	memcpy(s->poses, poses, count * sizeof(*s->poses));
	for (i = 0; i < count; i++)
		if ((i < s->target_count && s->targets[i].fullscreen) ||
		    (i < s->slot_count && s->slots[i].fullscreen))
			s->poses[i] = 0.0;
	s->pose_count = count;
}
static id
bg_content_in_panel(id self, SEL cmd, id panel)
{
	return (void)self, (void)cmd, content_in_panel(panel);
}
static id
bg_coverage(id self, SEL cmd, id config)
{
	CFArrayRef arr = mak4_background_coverage((CFDictionaryRef)config);
	return (void)self, (void)cmd, arr ? mak4_ar((id)arr) : nil;
}
static int
bg_theme_adaptive(struct bg_data *s, const char *assets)
{
	const char *want = assets ? assets : "";
	if (s->have_theme && s->theme_assets && !strcmp(s->theme_assets, want))
		return s->theme_adaptive;
	free(s->theme_assets), s->theme_assets = strdup(want);
	s->theme_adaptive = mak4_panel_theme_read(assets).adaptiveTransparency;
	return s->have_theme = s->theme_assets != NULL, s->theme_adaptive;
}

static void
bg_apply_appearance_full(id self, SEL cmd, id config, id coverage, id indices,
                         BOOL (^covered)(CGRect, uint64_t), BOOL animate)
{
	struct bg_data *s = bg_state(self);
	struct mak4_panel_appearance app = { MAK4_PANEL_ADAPTIVE, 0, 0, 1, 0 };
	id mode, layers;
	int pinned, pinned_covered, cfg_floating;
	double reference;
	unsigned long i, n;
	(void)cmd;
	if (!config || CNT(s->windows) != CNT(s->regions))
		return;
	mode = G(config, "opacityMode");
	app.mode = mak4_panel_opacity_mode(
		K(mode, "NSString") ? mak4_utf8(mode) : NULL,
		bg_theme_adaptive(s, assets_cstr(config)));
	cfg_floating = mak4_flag(G(config, "floating"));
	pinned = G(config, "panelCovered") != nil;
	pinned_covered = mak4_flag(G(config, "panelCovered"));
	reference = mak4_coverage_primary_height();
	for (i = 0, n = CNT(s->windows); i < n; i++) {
		uint64_t space;
		CGRect reg;
		if (indices &&
		    !MSG1(BOOL, indices, "containsIndex:", unsigned long, i))
			continue;
		space = i < s->target_count ? s->targets[i].space : 0;
		app.floating = cfg_floating && !(i < s->target_count &&
		                                 s->targets[i].fullscreen);
		reg = MRECT(AT(s->regions, i), "rectValue");
		app.screenCovered =
			pinned  ? pinned_covered :
			covered ? covered(reg, space) :
				  mak4_windows_cover((CFArrayRef)coverage, reg,
				                     reference);
		layers = panel_layers(AT(s->windows, i));
		if (CNT(layers) < SHL + 2)
			continue;
		mak4_panel_bg_animate_opacity(
			AT(layers, SHL), AT(layers, SHL + 1),
			mak4_panel_appearance_resolve(app).opaque ? 1.0 : 0.0,
			animate);
	}
}

static void
bg_apply_appearance(id self, SEL cmd, id config)
{
	(void)cmd;
	bg_apply_appearance_full(
		self, NULL, config,
		MSG1(id, (id)object_getClass(self), "coverage:", id, config),
		nil, NULL, YES);
}

static BOOL
bg_update_with_config(id self, SEL cmd, id config,
                      const struct mak4_space_target *targets, size_t count,
                      id hosts, BOOL update_appearance, id *error)
{
	struct bg_data *s = bg_state(self);
	id coverage_snap, shadow_val, err_msg = nil, windows_copy = nil,
				      new_regions = nil;
	CGColorRef fallback_color;
	struct mak4_blur blur = mak4_surface_blur(config);
	struct mak4_panel_config base_cfg = mak4_surface_config(config);
	const char *assets = assets_cstr(config),
		   *loc = mak4_panel_bg_location(config);
	char opaque_dir[PATH_MAX], errbuf[256] = "";
	struct mak4_panel_shadow_assets tiles = { 0 };
	struct mak4_panel_insets fixed_margins =
		mak4_panel_bg_fixed_margins(config, NULL);
	struct panel_bg_slot *new_slots = NULL;
	struct mak4_space_target *new_targets = NULL;
	CGRect *new_base_frames = NULL;
	double shared = bg_floatingness;
	int shadows, have_shadow, have_opaque = 0, strength, integrated;
	size_t i, j;
	(void)cmd;
	coverage_snap = update_appearance ? MSG1(id, (id)object_getClass(self),
	                                         "coverage:", id, config) :
	                                    nil;
	fallback_color = CGColorRetain(
		MSG(CGColorRef, mak4_panel_bg_color(config), "CGColor"));
	integrated = mak4_flag(G(config, "integrated"));
	shadow_val = G(config, "shadow");
	shadows = shadow_val ? mak4_flag(shadow_val) : 1;
	have_shadow =
		shadows && assets &&
		mak4_panel_shadow(assets, &tiles, errbuf, sizeof(errbuf));
	s->have_theme = 0;
	if (assets) {
		id mode = G(config, "opacityMode");
		const char *mc = K(mode, "NSString") ? mak4_utf8(mode) : NULL;
		if (mak4_panel_opacity_mode(
			    mc, bg_theme_adaptive(s, assets)) != 2) {
			snprintf(opaque_dir, sizeof(opaque_dir), "%s/solid",
			         assets);
			have_opaque = access(opaque_dir, F_OK) == 0;
		}
	} else {
		bg_theme_adaptive(s, NULL);
	}
	strength = blur.strength < 0  ? 0 :
	           blur.strength > 15 ? 15 :
	                                blur.strength;
	if (CNT(hosts) != count || (count && !targets)) {
		fprintf(stderr,
		        "Panel: background hosts (%lu) do not match Space "
		        "targets (%zu)\n",
		        CNT(hosts), count);
		err_msg = STR("Panel hosts do not match their Space targets");
		goto fail;
	}
	if (count) {
		new_slots = calloc(count, sizeof(*new_slots));
		new_targets = malloc(count * sizeof(*new_targets));
		new_base_frames = calloc(count, sizeof(*new_base_frames));
		if (!new_slots || !new_targets || !new_base_frames) {
			err_msg = STR("Out of memory");
			goto fail;
		}
		memcpy(new_targets, targets, count * sizeof(*new_targets));
		for (i = 0; i < count; i++)
			new_slots[i].endpoint_kind = -1;
	}
	windows_copy = hosts ? MID(hosts, "mutableCopy") :
	                       MC("NSMutableArray", "new");
	new_regions = MC("NSMutableArray", "new");
	if (!windows_copy || !new_regions) {
		err_msg = STR("Out of memory");
		goto fail;
	}
	for (i = 0; i < count; i++) {
		id screen = targets[i].screen, panel = AT(windows_copy, i),
		   artwork;
		struct mak4_panel_config slot_cfg = base_cfg;
		struct mak4_surface surf, docked_surf, float_surf;
		CGRect screen_frame, frame;
		CGFloat scale;
		int is_floating_desktop, is_animated, gap;
		double pose;
		struct panel_bg_slot *slot = &new_slots[i];
		if (!screen || !panel) {
			err_msg = STR("Missing screen or panel host window");
			goto fail;
		}
		screen_frame = mak4_frame(screen);
		scale = MSG(CGFloat, screen, "backingScaleFactor");
		if (scale <= 0)
			scale = 1.0;
		pose = targets[i].fullscreen ?
		               0.0 :
		               CLAMP01(i < s->pose_count ? s->poses[i] :
		                                           shared);
		bg_floatingness = pose;
		is_floating_desktop =
			base_cfg.floating && !targets[i].fullscreen;
		is_animated = is_floating_desktop && integrated;
		normalize_slot_cfg(&slot_cfg, targets[i].fullscreen != 0,
		                   integrated, pose);
		surf = mak4_surface_lcfg(slot_cfg, screen_frame,
		                         fixed_margins);
		frame = shadow_frame(surf, have_shadow, &tiles);
		if (is_floating_desktop) {
			struct mak4_panel_config pc = base_cfg;
			for (gap = 0; gap <= MAK4_PANEL_FLOATING_GAP; gap++) {
				pc.floatingness =
					(double)gap / MAK4_PANEL_FLOATING_GAP;
				frame = CGRectUnion(
					frame,
					shadow_frame(mak4_surface_lcfg(
							     pc, screen_frame,
							     fixed_margins),
					             have_shadow, &tiles));
			}
		}
		new_base_frames[i] = frame;
		if (!(artwork = content_in_panel(panel)) &&
		    !(artwork = ensure_artwork(panel, frame))) {
			err_msg = STR("Unsupported panel material contract");
			goto fail;
		}
		if (!mak4_space_bind(panel, &targets[i])) {
			err_msg = STR(
				"Native menu-Space assignment unavailable");
			goto fail;
		}
		if (!CGRectEqualToRect(mak4_frame(panel), frame))
			MV2(panel, "setFrame:display:", CGRect, frame, BOOL,
			    NO);
		mak4_setframe(artwork, mak4_bounds(MID(panel, "contentView")));
		mak4_add(new_regions,
		         mak4_rectval(mak4_panel_bg_coverage_region(
				 config, screen, targets[i].fullscreen != 0)));
		if (is_animated) {
			struct mak4_panel_config ep = base_cfg;
			ep.floatingness = 0.0;
			docked_surf = mak4_surface_lcfg(ep, screen_frame,
			                                fixed_margins);
			ep.floatingness = 1.0;
			float_surf = mak4_surface_lcfg(ep, screen_frame,
			                               fixed_margins);
		} else {
			docked_surf = float_surf = surf;
		}
		*slot = (struct panel_bg_slot){
			.config = slot_cfg,
			.fixed = fixed_margins,
			.screen_frame = screen_frame,
			.base_frame = frame,
			.scale = scale,
			.floating = is_animated,
			.fullscreen = targets[i].fullscreen != 0,
			.strength = strength,
			.endpoint_kind = -1,
			.noise = blur.noise,
			.contrast = blur.contrast,
			.pose = pose,
		};
		if (assets) {
			int stretch = MSG(CGFloat, panel,
			                  "backingScaleFactor") == scale;
			errbuf[0] = '\0';
			slot->frame_assets = mak4_panel_assets_retain(
				assets, loc, errbuf, sizeof(errbuf));
			if (!validate_slot_assets(slot->frame_assets,
			                          &docked_surf, &float_surf,
			                          is_animated, errbuf,
			                          sizeof(errbuf))) {
				char msg[320];
				snprintf(msg, sizeof(msg),
				         "Cannot render panel artwork: %s",
				         errbuf);
				err_msg = STR(msg);
				goto fail;
			}
			if (!(slot->docked_mask =
			              slot_mask(new_slots, i, windows_copy,
			                        assets, loc, stretch, scale, 0,
			                        &docked_surf, &err_msg)) ||
			    (is_animated &&
			     !(slot->floating_mask =
			               slot_mask(new_slots, i, windows_copy,
			                         assets, loc, stretch, scale,
			                         1, &float_surf, &err_msg))))
				goto fail;
			if (have_opaque) {
				char oerr[256] = "";
				slot->opaque_assets = mak4_panel_assets_retain(
					opaque_dir, loc, oerr, sizeof(oerr));
				if (slot->opaque_assets &&
				    !validate_slot_assets(
					    slot->opaque_assets, &docked_surf,
					    &float_surf, is_animated, oerr,
					    sizeof(oerr))) {
					mak4_panel_assets_release(
						slot->opaque_assets);
					slot->opaque_assets = NULL;
				}
			}
		}
	}
	if (count) {
		mak4_tx_begin();
		for (i = 0; i < count; i++)
			apply_slot_pose(&new_slots[i], AT(windows_copy, i),
			                new_slots[i].pose, &tiles, have_shadow,
			                fallback_color, 1);
		mak4_tx_commit();
	}
	release_slots(s), s->slots = new_slots, s->slot_count = count;
	mak4_rel(s->windows), s->windows = windows_copy;
	mak4_rel(s->regions), s->regions = new_regions;
	free(s->targets), s->targets = new_targets,
			  s->target_cap = s->target_count = count;
	free(s->base_frames), s->base_frames = new_base_frames,
			      s->base_frame_count = count;
	mak4_panel_shadow_release(&s->shadow_tiles),
		s->shadow_tiles = tiles, s->have_shadow = have_shadow;
	if (s->fallback_color)
		CGColorRelease(s->fallback_color);
	s->fallback_color = fallback_color, bg_floatingness = shared;
	if (update_appearance)
		bg_apply_appearance_full(self, NULL, config, coverage_snap,
		                         nil, NULL, YES);
	return YES;
fail:
	if (new_slots) {
		for (j = 0; j < count; j++)
			release_slot(&new_slots[j]);
		free(new_slots);
	}
	free(new_targets), free(new_base_frames);
	mak4_rel(windows_copy), mak4_rel(new_regions);
	CGColorRelease(fallback_color), bg_floatingness = shared;
	mak4_panel_shadow_release(&tiles);
	if (error)
		*error = err_msg;
	return NO;
}

static BOOL
bg_update_poses(id self, SEL cmd, const double *poses, size_t count)
{
	struct bg_data *s = bg_state(self);
	size_t i;
	int began = 0;
	(void)cmd;
	if (!poses || count != s->slot_count || count != CNT(s->windows))
		return NO;
	bg_set_poses(self, NULL, poses, count);
	for (i = 0; i < count; i++) {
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
	if (began)
		mak4_tx_commit();
	return YES;
}

static void
bg_clear(id self, SEL cmd)
{
	struct bg_data *s = bg_state(self);
	unsigned long i, n;
	id view;
	(void)cmd;
	release_slots(s);
	mak4_panel_shadow_release(&s->shadow_tiles);
	s->have_shadow = s->have_theme = 0;
	if (s->fallback_color)
		CGColorRelease(s->fallback_color), s->fallback_color = NULL;
	for (i = 0, n = CNT(s->windows); i < n; i++)
		if ((view = content_in_panel(AT(s->windows, i))))
			MV(view, "removeFromSuperview");
	MV(s->windows, "removeAllObjects");
	MV(s->regions, "removeAllObjects");
	s->target_count = s->base_frame_count = 0;
}

static double
bg_panel_opacity(id self, SEL cmd)
{
	struct bg_data *s = bg_state(self);
	id layers;
	(void)cmd;
	if (!CNT(s->windows) || CNT(s->windows) != CNT(s->regions))
		return 0.0;
	layers = panel_layers(AT(s->windows, 0));
	return CNT(layers) >= SHL + 2 ?
	               MSG(float, AT(layers, SHL + 1), "opacity") :
	               0.0;
}

static Class
init_bg_class(void *stub, uintptr_t arg)
{
	static const struct mak4_method_spec specs[] = {
		{ (IMP)bg_init, "init" },
		{ (IMP)bg_dealloc, "dealloc" },
		{ (IMP)bg_windows, "@@:|windows" },
		{ (IMP)bg_regions, "@@:|regions" },
		{ (IMP)bg_target_count, "Q@:|targetCount" },
		{ (IMP)bg_space_targets, "^v@:|spaceTargets" },
		{ (IMP)bg_add_target, "v@:^v|addTarget:" },
		{ (IMP)bg_base_frame_at,
		  "{CGRect={CGPoint=dd}{CGSize=dd}}@:Q|baseFrameAtIndex:" },
		{ (IMP)bg_panel_frame_at,
		  "{CGRect={CGPoint=dd}{CGSize=dd}}@:Q|panelFrameAtIndex:" },
		{ (IMP)bg_set_poses, "v@:^dQ|setPoses:count:" },
		{ (IMP)bg_update_poses, "B@:^dQ|updatePoses:count:" },
		{ (IMP)bg_content_in_panel, "@@:@|contentInPanel:" },
		{ (IMP)bg_update_with_config,
		  "B@:@^vQ@B^@|"
		  "updateWithConfig:targets:count:hosts:updateAppearance:"
		  "error:" },
		{ (IMP)bg_apply_appearance, "v@:@|applyAppearance:" },
		{ (IMP)bg_apply_appearance_full,
		  "v@:@@@?B|"
		  "applyAppearance:coverage:indices:covered:animate:" },
		{ (IMP)bg_clear, "v@:|clear" },
		{ (IMP)bg_panel_opacity, "d@:|panelOpacity" },
	};
	Class type;
	(void)stub, (void)arg;
	if (bg_class)
		return bg_class;
	if ((type = mak4_define_class_spec("NSObject", "MAK4PanelBackground",
	                                   sizeof(struct bg_data), specs,
	                                   LEN(specs), &bg_offset)))
		mak4_class_method(object_getClass((id)type),
		                  "coverage:", (IMP)bg_coverage, "@@:@");
	return bg_class = type;
}

id
mak4_panel_bg_create(void)
{
	Class cls = init_bg_class(NULL, 0);
	id obj = cls ? MID(MID((id)cls, "alloc"), "init") : nil;
	return obj ? mak4_ar(obj) : nil;
}

MAK4_CLASS_STUB(mak4_panel_bg_stub, "MAK4PanelBackground", init_bg_class);
