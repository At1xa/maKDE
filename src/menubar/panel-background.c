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

extern id const kCAGravityResize;
extern id const kCAAnimationDiscrete;
extern id const kCAFilterNearest;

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
	size_t target_count, target_cap;
	CGRect *base_frames;
	size_t base_frame_count;
	double *poses;
	size_t pose_count;
	struct panel_bg_slot *slots;
	size_t slot_count;
	struct mak4_panel_shadow_assets shadow_tiles;
	int have_shadow;
	CGColorRef fallback_color;
	char *theme_assets;
	int theme_adaptive, have_theme;
};

struct objc_class_stub {
	uintptr_t isa;
	Class (*__ptrauth(ptrauth_key_function_pointer, 1, 0xc671)
	               initializer)(void *, uintptr_t);
};

static BOOL bg_docked = NO;
static double bg_floatingness = 1.0;
static Class bg_class;
static ptrdiff_t bg_offset;
static char fx_gate_key, fx_noise_want_key, op_gen_key;
static unsigned long op_seq;
static id fx_map, noise_map, tr_wait, op_wait;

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

static void
set_frame(id obj, CGRect r)
{
	if (!CGRectEqualToRect(MSG(CGRect, obj, "frame"), r))
		MV1(obj, "setFrame:", CGRect, r);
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
	if (MSG(BOOL, layer, "isHidden") != hidden)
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
	if (fullscreen) {
		cfg->floating = 0;
		cfg->floatingness = 0.0;
	} else if (integrated && cfg->floating) {
		cfg->floatingness = pose;
	}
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
	id v = mak4_get(config, "panelAssets");

	return mak4_kind(v, "NSString") ? MSG(const char *, v, "UTF8String") :
	                                  NULL;
}

const char *
mak4_panel_bg_location(id config)
{
	id v = mak4_get(config, "location");

	return mak4_kind(v, "NSString") &&
	                       !strcmp(MSG(const char *, v, "UTF8String"),
	                               "bottom") ?
	               "bottom" :
	               "top";
}

id
mak4_panel_bg_color(id config)
{
	id fallback = MSG4(id, CLS("NSColor"),
	                   "colorWithSRGBRed:green:blue:alpha:", CGFloat, 0.16,
	                   CGFloat, 0.18, CGFloat, 0.20, CGFloat, 1.0);

	return mak4_surface_color(mak4_get(config, "background"), fallback);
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
		if (!mak4_flag(mak4_get(config, "floating")) &&
		    !mak4_get(config, "floatingness"))
			return config;
		resolved = MID(MID(config, "mutableCopy"), "autorelease");
		mak4_put(resolved, "floating", mak4_boolean(0));
		mak4_put(resolved, "floatingness", mak4_number(0.0));
		return resolved;
	}
	if (!mak4_flag(mak4_get(config, "integrated")) ||
	    !mak4_flag(mak4_get(config, "floating")))
		return config;
	resolved = MID(MID(config, "mutableCopy"), "autorelease");
	mak4_put(resolved, "floatingness", mak4_number(bg_floatingness));
	return resolved;
}

struct mak4_surface
mak4_panel_bg_surface(id config, id screen, BOOL fullscreen)
{
	CGRect frame = screen ? MSG(CGRect, screen, "frame") : CGRectZero;
	struct mak4_panel_config cfg = mak4_surface_config(config);

	normalize_slot_cfg(&cfg, fullscreen != 0,
	                   mak4_flag(mak4_get(config, "integrated")),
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
	frame = MSG(CGRect, screen, "frame");
	if (mak4_flag(mak4_get(config, "integrated")) &&
	    mak4_flag(mak4_get(config, "floating")) && !fullscreen) {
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

static id
validate_assets_layout(const char *dir, const char *location,
                       const struct mak4_surface *s, CGFloat scale,
                       const char *kind)
{
	char errbuf[256] = "", msg[320];
	struct mak4_panel_assets *assets;
	int ok;

	if (scale != 1.0 && scale != 2.0) {
		snprintf(msg, sizeof(msg),
		         "ERROR: %s: Invalid panel geometry\n", kind);
		return STR(msg);
	}
	assets = mak4_panel_assets_retain(dir, location, errbuf,
	                                  sizeof(errbuf));
	if (!assets) {
		snprintf(msg, sizeof(msg), "ERROR: %s: %s\n", kind, errbuf);
		return STR(msg);
	}
	ok = validate_slot_layout(assets, s, errbuf, sizeof(errbuf));
	mak4_panel_assets_release(assets);
	if (ok)
		return nil;
	snprintf(msg, sizeof(msg), "ERROR: %s: %s\n", kind, errbuf);
	return STR(msg);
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
		         MSG(const char *, margin_err, "UTF8String"));
		return STR(msgbuf);
	}
	loc = mak4_panel_bg_location(config);
	snprintf(opaque_dir, sizeof(opaque_dir), "%s/solid", assets);
	have_opaque = access(opaque_dir, F_OK) == 0;
	screens = MID(CLS("NSScreen"), "screens");
	n = mak4_count(screens);
	for (i = 0; i < n; i++) {
		BOOL fs;
		struct mak4_surface s;
		CGFloat scale;

		screen = mak4_at(screens, i);
		fs = mak4_native_fullscreen(mak4_screen_display(screen)) != 0;
		s = mak4_panel_bg_surface(config, screen, fs);
		scale = MSG(CGFloat, screen, "backingScaleFactor");
		if ((msg = validate_assets_layout(assets, loc, &s, scale,
		                                  "panel")))
			return msg;
		if (have_opaque &&
		    (msg = validate_assets_layout(opaque_dir, loc, &s, scale,
		                                  "opaque panel")))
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
	from = pres ? MSG(float, pres, "opacity") :
	              MSG(float, layer, "opacity");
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

static id
fx_map_get(id translucent)
{
	return fx_map ? MSG1(id, fx_map, "objectForKey:", id, translucent) :
	                nil;
}

static void
fx_map_bind(id translucent, id fx)
{
	if (!fx_map) {
		fx_map = MID(CLS("NSMapTable"), "weakToWeakObjectsMapTable");
		if (fx_map)
			CFRetain(fx_map);
	}
	if (fx_map && translucent && fx)
		MV2(fx_map, "setObject:forKey:", id, fx, id, translucent);
}

static id
wait_tok_put(id *tbl, unsigned long seq, id obj)
{
	id tok;

	if (!*tbl) {
		*tbl = MID(CLS("NSMapTable"), "strongToWeakObjectsMapTable");
		if (*tbl)
			CFRetain(*tbl);
	}
	if (!*tbl || !obj)
		return nil;
	tok = MSG1(id, CLS("NSNumber"),
	           "numberWithUnsignedLong:", unsigned long, seq);
	MV2(*tbl, "setObject:forKey:", id, obj, id, tok);
	return tok;
}

static id
wait_tok_take(id tbl, id tok)
{
	id obj;

	if (!tbl || !tok)
		return nil;
	obj = MSG1(id, tbl, "objectForKey:", id, tok);
	MV1(tbl, "removeObjectForKey:", id, tok);
	return obj;
}

static id
noise_map_get(id fx)
{
	return noise_map ? MSG1(id, noise_map, "objectForKey:", id, fx) : nil;
}

static void
noise_map_bind(id fx, id noise)
{
	if (!noise_map) {
		noise_map =
			MID(CLS("NSMapTable"), "weakToWeakObjectsMapTable");
		if (noise_map)
			CFRetain(noise_map);
	}
	if (noise_map && fx && noise)
		MV2(noise_map, "setObject:forKey:", id, noise, id, fx);
}

static CGImageRef
noise_tile_image(int strength)
{
	static int cached_str;
	static CGImageRef cached_img;
	uint32_t a[344], x[34], v;
	int32_t wd;
	struct timeval tv;
	CGColorSpaceRef cs;
	CGContextRef ctx;
	unsigned char *px;
	int i, rn = 34;

	if (strength <= 0)
		return NULL;
	if (cached_img && cached_str == strength)
		return cached_img;
	if (!(cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB)))
		return NULL;
	ctx = CGBitmapContextCreate(
		NULL, 256, 256, 8, 256 * 4, cs,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(cs);
	if (!ctx)
		return NULL;
	px = CGBitmapContextGetData(ctx);
	gettimeofday(&tv, NULL);
	wd = (int32_t)(tv.tv_usec / 1000);
	if (!wd)
		wd = 1;
	a[0] = (uint32_t)wd;
	for (i = 1; i < 31; i++) {
		wd = 16807 * (wd % 127773) - 2836 * (wd / 127773);
		if (wd < 0)
			wd += 2147483647;
		a[i] = (uint32_t)wd;
	}
	for (; i < 344; i++)
		a[i] = i < 34 ? a[i - 31] : a[i - 31] + a[i - 3];
	memcpy(x, a + 310, sizeof(x));
	for (i = 0; i < 65536; i++) {
		uint8_t val;

		v = x[(rn - 31) % 34] + x[(rn - 3) % 34];
		x[rn++ % 34] = v;
		val = (uint8_t)((v >> 1) % (uint32_t)strength);
		px[i * 4 + 0] = val;
		px[i * 4 + 1] = val;
		px[i * 4 + 2] = val;
		px[i * 4 + 3] = val;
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
	id noise = noise_map_get(fx), gcur, wcur;
	unsigned flags;
	int want;

	if (!noise)
		return;
	gcur = objc_getAssociatedObject(fx, &fx_gate_key);
	flags = gcur ? MSG(unsigned int, gcur, "unsignedIntValue") : 0u;
	wcur = objc_getAssociatedObject(fx, &fx_noise_want_key);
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
	cur = objc_getAssociatedObject(fx, &fx_gate_key);
	flags = cur ? MSG(unsigned int, cur, "unsignedIntValue") : 0u;
	next = off ? (flags | bit) : (flags & ~bit);
	if (cur && next == flags)
		return;
	objc_setAssociatedObject(fx, &fx_gate_key,
	                         MSG1(id, CLS("NSNumber"),
	                              "numberWithUnsignedInt:", unsigned int,
	                              next),
	                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	mak4_panel_material_set_enabled(fx, next == 0u);
	fx_sync_noise(fx);
}

void
mak4_panel_bg_animate_opacity(id translucent, id opaque, double target,
                              BOOL animate)
{
	int changed, has_opaque, animated;
	float visible;
	id hold, pair[2], vals, times, fx, seq_num;
	unsigned long seq;

	if (!translucent || !opaque)
		return;
	seq = ++op_seq;
	seq_num = MSG1(id, CLS("NSNumber"),
	               "numberWithUnsignedLong:", unsigned long, seq);
	objc_setAssociatedObject(translucent, &op_gen_key, seq_num,
	                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	fx = fx_map_get(translucent);
	has_opaque = MID(opaque, "contents") != nil ||
	             mak4_count(MID(opaque, "sublayers")) > 0;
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
		id t_tok = wait_tok_put(&tr_wait, seq, translucent);
		id o_tok = wait_tok_put(&op_wait, seq, opaque);
		int disable_fx = visible == 0.0f;

		if (t_tok)
			CFRetain(t_tok);
		if (o_tok)
			CFRetain(o_tok);
		dispatch_after(
			dispatch_time(DISPATCH_TIME_NOW,
			              (int64_t)MAK4_PANEL_LONG_DURATION *
			                      NSEC_PER_MSEC),
			dispatch_get_main_queue(), ^{
			  id tr = wait_tok_take(tr_wait, t_tok);
			  id op = wait_tok_take(op_wait, o_tok);
			  id cur_num = tr ? objc_getAssociatedObject(
						    tr, &op_gen_key) :
			                    nil;

			  if (t_tok)
				  CFRelease(t_tok);
			  if (o_tok)
				  CFRelease(o_tok);
			  if (!tr || !cur_num ||
			      MSG(unsigned long, cur_num,
			          "unsignedLongValue") != seq)
				  return;
			  if (disable_fx) {
				  fx_set_gate(fx_map_get(tr), FX_GATE_OPAQUE,
				              1);
			  } else if (op && MSG(float, op, "opacity") == 0.0f &&
			             !MSG1(id, op, "animationForKey:", id,
			                   STR("panelOpacity"))) {
				  mak4_tx_begin();
				  set_hidden(op, YES);
				  mak4_tx_commit();
			  }
			});
	}
	if (!changed && MSG(float, translucent, "opacity") == visible)
		return;
	mak4_tx_begin();
	MV1(translucent, "setOpacity:", float, visible);
	MV1(translucent, "removeAnimationForKey:", id,
	    STR("translucentVisibility"));
	if (visible == 0.0f && animated) {
		hold = MSG1(id, CLS("CAKeyframeAnimation"),
		            "animationWithKeyPath:", id, STR("opacity"));
		pair[0] = mak4_integer(1);
		pair[1] = mak4_integer(0);
		vals = MSG2(id, CLS("NSArray"),
		            "arrayWithObjects:count:", id *, pair,
		            unsigned long, 2);
		pair[0] = mak4_integer(0);
		pair[1] = mak4_integer(1);
		times = MSG2(id, CLS("NSArray"),
		             "arrayWithObjects:count:", id *, pair,
		             unsigned long, 2);
		MV1(hold, "setValues:", id, vals);
		MV1(hold, "setKeyTimes:", id, times);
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
	memset(s, 0, sizeof(*s));
	s->endpoint_kind = -1;
}

static void
release_slots(struct bg_data *s)
{
	size_t i;

	for (i = 0; i < s->slot_count; i++)
		release_slot(&s->slots[i]);
	free(s->slots);
	s->slots = NULL;
	s->slot_count = 0;
}

static id
content_in_panel(id panel)
{
	id subs, view, ident;
	unsigned long i, n;

	if (!panel)
		return nil;
	subs = MID(MID(panel, "contentView"), "subviews");
	for (i = 0, n = mak4_count(subs); i < n; i++) {
		view = mak4_at(subs, i);
		ident = MID(view, "identifier");
		if (mak4_kind(ident, "NSString") &&
		    !strcmp(MSG(const char *, ident, "UTF8String"),
		            "mak4.panel-artwork"))
			return view;
	}
	return nil;
}

void
mak4_panel_bg_set_visible(id panel, BOOL visible)
{
	id art, subs, fx;

	if (!panel)
		return;
	subs = (art = content_in_panel(panel)) ? MID(art, "subviews") : nil;
	if (!mak4_count(subs))
		return;
	fx = mak4_at(subs, 0);
	if (mak4_kind(fx, "NSVisualEffectView"))
		fx_set_gate(fx, FX_GATE_HIDDEN, !visible);
}

static id
panel_layers(id panel)
{
	id art = content_in_panel(panel), subs;
	unsigned long n;

	if (!art || !(n = mak4_count((subs = MID(art, "subviews")))))
		return nil;
	return MID(MID(mak4_at(subs, n - 1), "layer"), "sublayers");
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
             const struct mak4_panel_shadow_assets *tiles,
             struct mak4_panel_shadow *out)
{
	struct mak4_panel_shadow shadow = { 0 };
	struct mak4_panel_insets p;

	if (have_shadow) {
		struct mak4_panel_size sizes[8];
		struct mak4_panel_insets hints;

		shadow_inputs(tiles, sizes, &hints);
		shadow = mak4_panel_shadow_layout(s.geometry, sizes, hints);
	}
	if (out)
		*out = shadow;
	p = shadow.padding;
	return CGRectMake(CGRectGetMinX(s.window) - p.left,
	                  CGRectGetMinY(s.window) - p.bottom,
	                  s.window.size.width + p.left + p.right,
	                  s.window.size.height + p.top + p.bottom);
}

static id
ensure_artwork(id panel, CGRect frame)
{
	id view, fx, noise, overlay, sublayers, layer, nl, nmask, rx, ry, tile;
	int t;

	view = MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
	            CGRectMake(0, 0, frame.size.width, frame.size.height));
	fx = MSG1(id, MID(CLS("NSVisualEffectView"), "alloc"),
	          "initWithFrame:", CGRect, CGRectZero);
	noise = MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
	             CGRectZero);
	overlay = MSG1(id, MID(CLS("NSView"), "alloc"),
	               "initWithFrame:", CGRect, MSG(CGRect, view, "bounds"));
	if (!mak4_panel_material_install(fx)) {
		CFRelease(overlay);
		CFRelease(noise);
		CFRelease(fx);
		CFRelease(view);
		return nil;
	}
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
	nmask = MID(CLS("CALayer"), "layer");
	MV1(nmask, "setActions:", id, mak4_no_layer_actions());
	MV1(nl, "setMask:", id, nmask);
	rx = MID(CLS("CAReplicatorLayer"), "layer");
	ry = MID(CLS("CAReplicatorLayer"), "layer");
	tile = MID(CLS("CALayer"), "layer");
	MV1(rx, "setActions:", id, mak4_no_layer_actions());
	MV1(ry, "setActions:", id, mak4_no_layer_actions());
	MV1(tile, "setActions:", id, mak4_no_layer_actions());
	MV1(tile, "setContentsGravity:", id, kCAGravityResize);
	MV1(tile, "setMinificationFilter:", id, kCAFilterNearest);
	MV1(tile, "setMagnificationFilter:", id, kCAFilterNearest);
	MV1(tile, "setEdgeAntialiasingMask:", unsigned int, 0);
	MV1(ry, "addSublayer:", id, tile);
	MV1(rx, "addSublayer:", id, ry);
	MV1(nl, "addSublayer:", id, rx);
	noise_map_bind(fx, noise);
	MV1(overlay, "setWantsLayer:", BOOL, YES);
	sublayers = MID(CLS("NSMutableArray"), "new");
	for (t = 0; t < MAK4_PANEL_BG_SHADOW_LAYERS + 2; t++) {
		layer = MID(CLS("CALayer"), "layer");
		if (t < MAK4_PANEL_BG_SHADOW_LAYERS)
			MV1(layer, "setActions:", id, mak4_no_layer_actions());
		else if (t == MAK4_PANEL_BG_SHADOW_LAYERS + 1)
			MV1(layer, "setOpacity:", float, 0.0f);
		MV1(sublayers, "addObject:", id, layer);
	}
	MV1(MID(overlay, "layer"), "setSublayers:", id, sublayers);
	fx_map_bind(mak4_at(sublayers, MAK4_PANEL_BG_SHADOW_LAYERS), fx);
	CFRelease(sublayers);
	MV1(view, "addSubview:", id, fx);
	MV1(view, "addSubview:", id, noise);
	MV1(view, "addSubview:", id, overlay);
	MSG3(void, MID(panel, "contentView"),
	     "addSubview:positioned:relativeTo:", id, view, long, WINDOW_BELOW,
	     id, nil);
	CFRelease(overlay);
	CFRelease(noise);
	CFRelease(fx);
	return MID(view, "autorelease");
}

static id
ensure_piece_sublayers(id parent)
{
	id subs = MID(parent, "sublayers"), sub;
	int i;

	if (mak4_count(subs) == MAK4_FRAME_PARTS)
		return subs;
	subs = MSG1(id, CLS("NSMutableArray"),
	            "arrayWithCapacity:", unsigned long, MAK4_FRAME_PARTS);
	for (i = 0; i < MAK4_FRAME_PARTS; i++) {
		sub = MID(CLS("CALayer"), "layer");
		MV1(sub, "setActions:", id, mak4_no_layer_actions());
		MV1(sub, "setContentsGravity:", id, kCAGravityResize);
		MV1(sub, "setEdgeAntialiasingMask:", unsigned int, 0);
		MV1(subs, "addObject:", id, sub);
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
	if (subs && mak4_count(MID(layer, "sublayers")))
		MV1(layer, "setSublayers:", id, nil);
	if (subs && MSG(BOOL, layer, "masksToBounds"))
		MV1(layer, "setMasksToBounds:", BOOL, NO);
}

static void
configure_piece_layer(id layer, const struct mak4_frame_piece_rect *pr,
                      double panel_height, CGFloat scale, int update_contents)
{
	const struct mak4_frame_piece *p = pr->piece;
	CGRect rect;

	if (!p || pr->w <= 0.0 || pr->h <= 0.0) {
		set_hidden(layer, YES);
		if (update_contents)
			clear_piece_layer(layer, 1, 1, 1);
		return;
	}
	rect = CGRectMake(pr->x, panel_height - pr->y - pr->h, pr->w, pr->h);
	set_hidden(layer, NO);
	set_frame(layer, rect);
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
		long nx = (long)ceil(pr->w / p->w);
		long ny = (long)ceil(pr->h / p->h);
		CGRect bounds = CGRectMake(0, 0, pr->w, pr->h);
		CGRect tile_frame = CGRectMake(0, pr->h - p->h, p->w, p->h);

		if (nx < 1)
			nx = 1;
		if (ny < 1)
			ny = 1;
		if (update_contents)
			clear_piece_layer(layer, 1, 1, 0);
		if (!MSG(BOOL, layer, "masksToBounds"))
			MV1(layer, "setMasksToBounds:", BOOL, YES);
		subs = MID(layer, "sublayers");
		rx = mak4_count(subs) ? mak4_at(subs, 0) : nil;
		rsubs = rx ? MID(rx, "sublayers") : nil;
		ry = mak4_count(rsubs) ? mak4_at(rsubs, 0) : nil;
		if (!mak4_kind(rx, "CAReplicatorLayer") ||
		    !mak4_kind(ry, "CAReplicatorLayer") ||
		    mak4_count(MID(ry, "sublayers")) != 1) {
			rx = MID(CLS("CAReplicatorLayer"), "layer");
			ry = MID(CLS("CAReplicatorLayer"), "layer");
			tile = MID(CLS("CALayer"), "layer");
			MV1(rx, "setActions:", id, mak4_no_layer_actions());
			MV1(ry, "setActions:", id, mak4_no_layer_actions());
			MV1(tile, "setActions:", id, mak4_no_layer_actions());
			MV1(tile, "setContentsGravity:", id, kCAGravityResize);
			MV1(tile, "setEdgeAntialiasingMask:", unsigned int, 0);
			MV1(ry, "addSublayer:", id, tile);
			MV1(rx, "addSublayer:", id, ry);
			arr = MSG2(id, CLS("NSArray"),
			           "arrayWithObjects:count:", id *, &rx,
			           unsigned long, 1);
			MV1(layer, "setSublayers:", id, arr);
		} else {
			tile = mak4_at(MID(ry, "sublayers"), 0);
		}
		set_frame(rx, bounds);
		if (MSG(long, rx, "instanceCount") != nx)
			MV1(rx, "setInstanceCount:", long, nx);
		MV1(rx, "setInstanceTransform:", struct transform3d,
		    translate3d(p->w, 0, 0));
		set_frame(ry, bounds);
		if (MSG(long, ry, "instanceCount") != ny)
			MV1(ry, "setInstanceCount:", long, ny);
		MV1(ry, "setInstanceTransform:", struct transform3d,
		    translate3d(0, -p->h, 0));
		set_frame(tile, tile_frame);
		set_contents(tile, p->image);
		set_scale(tile, scale);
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
	struct mak4_frame_piece_rect parts[MAK4_FRAME_PARTS];
	struct mak4_frame_piece_rect mask_parts[MAK4_FRAME_PARTS];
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
		if (mak4_count(MID(host_layer, "sublayers")))
			MV1(host_layer, "setSublayers:", id, nil);
		set_bg_color(host_layer, with_bg ? fallback_color : NULL);
		return;
	}
	set_bg_color(host_layer, NULL);
	subs = ensure_piece_sublayers(host_layer);
	for (i = 0; i < MAK4_FRAME_PARTS; i++)
		configure_piece_layer(mak4_at(subs, i), &parts[i], h, scale,
		                      update_contents);
	center_layer = mak4_at(subs, MAK4_FRAME_CENTER);
	if (composed) {
		id mask_root = MID(center_layer, "mask"), mask_subs;
		CGRect bounds = CGRectMake(0, 0, w, h);

		if (!mask_root) {
			mask_root = MID(CLS("CALayer"), "layer");
			MV1(mask_root, "setActions:", id,
			    mak4_no_layer_actions());
			MV1(center_layer, "setMask:", id, mask_root);
		}
		set_frame(mask_root, bounds);
		set_scale(mask_root, scale);
		mask_subs = ensure_piece_sublayers(mask_root);
		for (i = 0; i < MAK4_FRAME_PARTS; i++)
			configure_piece_layer(mak4_at(mask_subs, i),
			                      &mask_parts[i], h, scale,
			                      update_contents);
	} else if (MID(center_layer, "mask")) {
		MV1(center_layer, "setMask:", id, nil);
	}
}

static void
apply_slot_noise(id effect, id noise, const struct panel_bg_slot *slot,
                 CGRect panel_rect, CGImageRef mask_img)
{
	int want_noise =
		slot->scale > 1.0 && slot->noise > 0 && slot->strength > 0;
	id nl, nmask, nsubs, rx, rsubs, ry, tsubs, tile;
	CGRect fr;

	objc_setAssociatedObject(effect, &fx_noise_want_key,
	                         mak4_integer(want_noise),
	                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	if (!noise)
		return;
	set_frame(noise, panel_rect);
	nl = MID(noise, "layer");
	fr = CGRectMake(0, 0, panel_rect.size.width, panel_rect.size.height);
	nmask = nl ? MID(nl, "mask") : nil;
	if (!mask_img) {
		if (nl && nmask)
			MV1(nl, "setMask:", id, nil);
	} else if (nl) {
		CGRect ctr = CGRectMake(0, 0, 1, 1);
		double mw = (double)CGImageGetWidth(mask_img);

		if (!nmask) {
			nmask = MID(CLS("CALayer"), "layer");
			MV1(nmask, "setActions:", id, mak4_no_layer_actions());
			MV1(nl, "setMask:", id, nmask);
		}
		if (mw < lround(panel_rect.size.width * slot->scale) && mw > 2)
			ctr = CGRectMake(((mw - 2.0) / 2.0) / mw, 0, 2.0 / mw,
			                 1.0);
		set_contents(nmask, mask_img);
		set_scale(nmask, slot->scale);
		if (!CGRectEqualToRect(MSG(CGRect, nmask, "contentsCenter"),
		                       ctr))
			MV1(nmask, "setContentsCenter:", CGRect, ctr);
		set_frame(nmask, fr);
	}
	if (want_noise && nl && mak4_count((nsubs = MID(nl, "sublayers")))) {
		rx = mak4_at(nsubs, 0);
		rsubs = rx ? MID(rx, "sublayers") : nil;
		ry = mak4_count(rsubs) ? mak4_at(rsubs, 0) : nil;
		tsubs = ry ? MID(ry, "sublayers") : nil;
		tile = mak4_count(tsubs) ? mak4_at(tsubs, 0) : nil;
		if (rx && ry && tile) {
			double tile_pt = 256.0 / slot->scale;
			long nx = (long)ceil(panel_rect.size.width / tile_pt);
			long ny = (long)ceil(panel_rect.size.height / tile_pt);
			CGImageRef nimg = noise_tile_image(slot->noise);

			if (nx < 1)
				nx = 1;
			if (ny < 1)
				ny = 1;
			set_frame(rx, fr);
			if (MSG(long, rx, "instanceCount") != nx)
				MV1(rx, "setInstanceCount:", long, nx);
			MV1(rx, "setInstanceTransform:", struct transform3d,
			    translate3d(tile_pt, 0, 0));
			set_frame(ry, fr);
			if (MSG(long, ry, "instanceCount") != ny)
				MV1(ry, "setInstanceCount:", long, ny);
			MV1(ry, "setInstanceTransform:", struct transform3d,
			    translate3d(0, tile_pt, 0));
			set_frame(tile, CGRectMake(0, 0, tile_pt, tile_pt));
			set_contents(tile, nimg);
			set_scale(tile, slot->scale);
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

	if (!slot || !panel)
		return;
	artwork = content_in_panel(panel);
	if (!artwork || mak4_count((subs = MID(artwork, "subviews"))) < 2)
		return;
	effect = mak4_at(subs, 0);
	noise = mak4_count(subs) >= 3 ? mak4_at(subs, 1) : nil;
	layers = MID(MID(mak4_at(subs, mak4_count(subs) - 1), "layer"),
	             "sublayers");
	if (!mak4_kind(effect, "NSVisualEffectView") ||
	    mak4_count(layers) < MAK4_PANEL_BG_SHADOW_LAYERS + 2)
		return;
	frame_layer = mak4_at(layers, MAK4_PANEL_BG_SHADOW_LAYERS);
	opaque_layer = mak4_at(layers, MAK4_PANEL_BG_SHADOW_LAYERS + 1);

	cfg = slot->config;
	if (slot->fullscreen) {
		pose = 0.0;
		cfg.floating = 0;
		cfg.floatingness = 0.0;
	} else {
		pose = pose < 0.0 ? 0.0 : pose > 1.0 ? 1.0 : pose;
		if (slot->floating)
			cfg.floatingness = pose;
	}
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

	want_kind =
		(slot->floating && !slot->fullscreen && pose > 1e-6) ? 1 : 0;
	swap_endpoint = force || want_kind != slot->endpoint_kind;
	mask_img = want_kind ? slot->floating_mask : slot->docked_mask;

	set_frame(effect, panel_rect);
	if (swap_endpoint) {
		char ident[128];
		int ce = slot->contrast.enabled != 0;
		long cm =
			lround(ce ? slot->contrast.contrast * 1000.0 : 1000.0);
		long im = lround(ce ? slot->contrast.intensity * 1000.0 :
		                      1000.0);
		long sm = lround(ce ? slot->contrast.saturation * 1000.0 :
		                      1000.0);

		snprintf(ident, sizeof(ident), "%d/%d/%ld/%ld/%ld/%d/%p",
		         slot->strength, ce, cm, im, sm, want_kind,
		         (const void *)mask_img);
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
	apply_slot_noise(effect, noise, slot, panel_rect, mask_img);

	if (have_shadow && tiles) {
		struct mak4_panel_size sizes[8];
		struct mak4_panel_insets hints;

		shadow_inputs(tiles, sizes, &hints);
		shadow = mak4_panel_shadow_layout_continuous(cg, sizes, hints);
	}
	for (t = 0; t < MAK4_PANEL_BG_SHADOW_LAYERS; t++) {
		id tile = mak4_at(layers, t);
		struct mak4_panel_shadow_tile st = shadow.tiles[t];
		double tw, th;
		CGRect dest, crop;

		if (!have_shadow || !(st.dest.w > 0 && st.dest.h > 0)) {
			if (MID(tile, "contents"))
				MV1(tile, "setContents:", id, nil);
			set_hidden(tile, YES);
			continue;
		}
		tw = tiles->sizes[t][0];
		th = tiles->sizes[t][1];
		dest = local_rect(w_rect, slot->base_frame, st.dest.x,
		                  st.dest.y, st.dest.w, st.dest.h);
		crop = CGRectMake(st.crop.x / tw,
		                  1.0 - (st.crop.y + st.crop.h) / th,
		                  st.crop.w / tw, st.crop.h / th);
		set_hidden(tile, NO);
		set_frame(tile, dest);
		set_contents(tile, tiles->tiles[t]);
		if (!CGRectEqualToRect(MSG(CGRect, tile, "contentsRect"),
		                       crop))
			MV1(tile, "setContentsRect:", CGRect, crop);
		if (!MSG1(BOOL, MID(tile, "contentsGravity"), "isEqual:", id,
		          kCAGravityResize))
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

static int
mask_surf_eq(const struct mak4_surface *a, const struct mak4_surface *b)
{
	return a->borders == b->borders &&
	       a->frame.size.width == b->frame.size.width &&
	       a->frame.size.height == b->frame.size.height;
}

static CGImageRef
reuse_slot_mask(const struct panel_bg_slot *slots, size_t count,
                id windows_copy, int stretch, CGFloat scale, int want_floating,
                const struct mak4_surface *target)
{
	size_t k;

	for (k = 0; k < count; k++) {
		const struct panel_bg_slot *prev = &slots[k];
		struct mak4_panel_config pcfg = prev->config;
		struct mak4_surface psurf;
		CGImageRef cand = want_floating ? prev->floating_mask :
		                                  prev->docked_mask;
		int pstretch;

		if (!cand || prev->scale != scale)
			continue;
		pstretch = MSG(CGFloat, mak4_at(windows_copy, k),
		               "backingScaleFactor") == prev->scale;
		if (pstretch != stretch)
			continue;
		if (want_floating) {
			pcfg.floatingness = 1.0;
		} else if (prev->fullscreen || prev->floating) {
			pcfg.floating = 0;
			pcfg.floatingness = 0.0;
		}
		psurf = mak4_surface_lcfg(pcfg, prev->screen_frame,
		                          prev->fixed);
		if (mask_surf_eq(&psurf, target))
			return CGImageRetain(cand);
	}
	return NULL;
}

static CGImageRef
build_mask(id panel, const char *dir, const char *loc,
           const struct mak4_surface *s, CGFloat scale, id *err_msg)
{
	char errbuf[256] = "", msg[320];
	CGImageRef (*fn)(const char *, const char *, unsigned, double, double,
	                 double, char *, size_t);
	CGImageRef img;

	fn = MSG(CGFloat, panel, "backingScaleFactor") == scale ?
	             mak4_panel_stretch_mask :
	             mak4_panel_mask;
	img = fn(dir, loc, s->borders, s->frame.size.width,
	         s->frame.size.height, scale, errbuf, sizeof(errbuf));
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
	struct objc_super super = { self, objc_getClass("NSObject") };
	struct bg_data *s;

	self = ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super,
	                                                             cmd);
	if (!self)
		return nil;
	s = bg_state(self);
	s->windows = MID(CLS("NSMutableArray"), "new");
	s->regions = MID(CLS("NSMutableArray"), "new");
	return self;
}

static void
bg_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	struct bg_data *s = bg_state(self);

	release_slots(s);
	mak4_panel_shadow_release(&s->shadow_tiles);
	if (s->fallback_color) {
		CGColorRelease(s->fallback_color);
		s->fallback_color = NULL;
	}
	free(s->targets);
	free(s->base_frames);
	free(s->poses);
	free(s->theme_assets);
	mak4_assign(&s->windows, nil);
	mak4_assign(&s->regions, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static id
bg_windows(id self, SEL cmd)
{
	(void)cmd;
	return bg_state(self)->windows;
}

static id
bg_regions(id self, SEL cmd)
{
	(void)cmd;
	return bg_state(self)->regions;
}

static size_t
bg_target_count(id self, SEL cmd)
{
	(void)cmd;
	return bg_state(self)->target_count;
}

static const struct mak4_space_target *
bg_space_targets(id self, SEL cmd)
{
	(void)cmd;
	return bg_state(self)->targets;
}

static CGRect
bg_base_frame_at(id self, SEL cmd, size_t index)
{
	struct bg_data *s = bg_state(self);

	(void)cmd;
	return index < s->base_frame_count ? s->base_frames[index] :
	                                     CGRectZero;
}

static CGRect
bg_panel_frame_at(id self, SEL cmd, size_t index)
{
	struct bg_data *s = bg_state(self);

	(void)cmd;
	return index < s->slot_count ? s->slots[index].current_panel_rect :
	                               CGRectZero;
}

static void
bg_add_target(id self, SEL cmd, const struct mak4_space_target *target)
{
	struct bg_data *s = bg_state(self);

	(void)cmd;
	if (!target)
		return;
	if (s->target_count == s->target_cap) {
		size_t next = s->target_cap ? s->target_cap * 2 : 4;
		struct mak4_space_target *grown =
			realloc(s->targets, next * sizeof(*s->targets));

		if (!grown)
			return;
		s->targets = grown;
		s->target_cap = next;
	}
	s->targets[s->target_count++] = *target;
}

static void
bg_set_poses(id self, SEL cmd, const double *poses, size_t count)
{
	struct bg_data *s = bg_state(self);

	(void)cmd;
	free(s->poses);
	s->poses = NULL;
	s->pose_count = 0;
	if (poses && count && (s->poses = malloc(count * sizeof(*s->poses)))) {
		size_t i;

		memcpy(s->poses, poses, count * sizeof(*s->poses));
		for (i = 0; i < count; i++) {
			if ((i < s->target_count &&
			     s->targets[i].fullscreen) ||
			    (i < s->slot_count && s->slots[i].fullscreen))
				s->poses[i] = 0.0;
		}
		s->pose_count = count;
	}
}

static id
bg_content_in_panel(id self, SEL cmd, id panel)
{
	(void)self;
	(void)cmd;
	return content_in_panel(panel);
}

static id
bg_coverage(id self, SEL cmd, id config)
{
	CFArrayRef arr;

	(void)self;
	(void)cmd;
	arr = mak4_background_coverage((CFDictionaryRef)config);
	return arr ? MID((id)arr, "autorelease") : nil;
}

static int
bg_theme_adaptive(struct bg_data *s, const char *assets)
{
	const char *want = assets ? assets : "";

	if (s->have_theme && s->theme_assets && !strcmp(s->theme_assets, want))
		return s->theme_adaptive;
	free(s->theme_assets);
	s->theme_assets = strdup(want);
	s->theme_adaptive = mak4_panel_theme_read(assets).adaptiveTransparency;
	s->have_theme = s->theme_assets != NULL;
	return s->theme_adaptive;
}

static void
bg_apply_appearance_full(id self, SEL cmd, id config, id coverage, id indices,
                         BOOL (^covered)(CGRect, uint64_t), BOOL animate)
{
	struct bg_data *s = bg_state(self);
	struct mak4_panel_appearance appearance = { MAK4_PANEL_ADAPTIVE, 0, 0,
	                                            1, 0 };
	id mode, layers;
	const char *assets;
	int pinned, pinned_covered, cfg_floating;
	double reference;
	unsigned long i, n;

	(void)cmd;
	if (!config || mak4_count(s->windows) != mak4_count(s->regions))
		return;
	mode = mak4_get(config, "opacityMode");
	assets = assets_cstr(config);
	appearance.mode = mak4_panel_opacity_mode(
		mak4_kind(mode, "NSString") ?
			MSG(const char *, mode, "UTF8String") :
			NULL,
		bg_theme_adaptive(s, assets));
	cfg_floating = mak4_flag(mak4_get(config, "floating"));
	pinned = mak4_get(config, "panelCovered") != nil;
	pinned_covered = mak4_flag(mak4_get(config, "panelCovered"));
	reference = mak4_coverage_primary_height();
	for (i = 0, n = mak4_count(s->windows); i < n; i++) {
		uint64_t space;
		CGRect reg;

		if (indices &&
		    !MSG1(BOOL, indices, "containsIndex:", unsigned long, i))
			continue;
		space = i < s->target_count ? s->targets[i].space : 0;
		appearance.floating =
			cfg_floating &&
			!(i < s->target_count && s->targets[i].fullscreen);
		reg = MSG(CGRect, mak4_at(s->regions, i), "rectValue");
		appearance.screenCovered =
			pinned  ? pinned_covered :
			covered ? covered(reg, space) :
				  mak4_windows_cover((CFArrayRef)coverage, reg,
				                     reference);
		layers = panel_layers(mak4_at(s->windows, i));
		if (mak4_count(layers) < MAK4_PANEL_BG_SHADOW_LAYERS + 2)
			continue;
		mak4_panel_bg_animate_opacity(
			mak4_at(layers, MAK4_PANEL_BG_SHADOW_LAYERS),
			mak4_at(layers, MAK4_PANEL_BG_SHADOW_LAYERS + 1),
			mak4_panel_appearance_resolve(appearance).opaque ?
				1.0 :
				0.0,
			animate);
	}
}

static void
bg_apply_appearance(id self, SEL cmd, id config)
{
	id cov;

	(void)cmd;
	cov = MSG1(id, (id)object_getClass(self), "coverage:", id, config);
	bg_apply_appearance_full(self, NULL, config, cov, nil, NULL, YES);
}

static BOOL
bg_update_with_config(id self, SEL cmd, id config,
                      const struct mak4_space_target *targets, size_t count,
                      id hosts, BOOL update_appearance, id *error)
{
	struct bg_data *s = bg_state(self);
	id coverage_snap, shadow_val, err_msg = nil, windows_copy = nil;
	id new_regions = nil;
	CGColorRef fallback_color;
	struct mak4_blur blur;
	struct mak4_panel_config base_cfg;
	const char *assets, *loc;
	char opaque_dir[PATH_MAX], errbuf[256] = "";
	struct mak4_panel_shadow_assets tiles = { 0 };
	struct mak4_panel_insets fixed_margins;
	struct panel_bg_slot *new_slots = NULL;
	struct mak4_space_target *new_targets = NULL;
	CGRect *new_base_frames = NULL;
	double shared = bg_floatingness;
	int shadows, have_shadow, have_opaque, strength, integrated;
	size_t i, j;

	(void)cmd;
	coverage_snap = update_appearance ? MSG1(id, (id)object_getClass(self),
	                                         "coverage:", id, config) :
	                                    nil;
	fallback_color = CGColorRetain(
		MSG(CGColorRef, mak4_panel_bg_color(config), "CGColor"));
	blur = mak4_surface_blur(config);
	base_cfg = mak4_surface_config(config);
	integrated = mak4_flag(mak4_get(config, "integrated"));
	shadow_val = mak4_get(config, "shadow");
	shadows = shadow_val ? mak4_flag(shadow_val) : 1;
	assets = assets_cstr(config);
	have_shadow =
		shadows && assets &&
		mak4_panel_shadow(assets, &tiles, errbuf, sizeof(errbuf));
	have_opaque = 0;
	s->have_theme = 0;
	if (assets) {
		id mode = mak4_get(config, "opacityMode");
		const char *mode_cstr =
			mak4_kind(mode, "NSString") ?
				MSG(const char *, mode, "UTF8String") :
				NULL;

		if (mak4_panel_opacity_mode(
			    mode_cstr, bg_theme_adaptive(s, assets)) != 2) {
			snprintf(opaque_dir, sizeof(opaque_dir), "%s/solid",
			         assets);
			have_opaque = access(opaque_dir, F_OK) == 0;
		}
	} else {
		bg_theme_adaptive(s, NULL);
	}
	fixed_margins = mak4_panel_bg_fixed_margins(config, NULL);
	loc = mak4_panel_bg_location(config);
	strength = blur.strength < 0  ? 0 :
	           blur.strength > 15 ? 15 :
	                                blur.strength;

	if (mak4_count(hosts) != count || (count && !targets)) {
		fprintf(stderr,
		        "Panel: background hosts (%lu) do not match Space "
		        "targets (%zu)\n",
		        mak4_count(hosts), count);
		CGColorRelease(fallback_color);
		mak4_panel_shadow_release(&tiles);
		if (error)
			*error = STR("Panel hosts do not match their Space "
			             "targets");
		return NO;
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
	                       MID(CLS("NSMutableArray"), "new");
	new_regions = MID(CLS("NSMutableArray"), "new");
	if (!windows_copy || !new_regions) {
		err_msg = STR("Out of memory");
		goto fail;
	}

	for (i = 0; i < count; i++) {
		id screen = targets[i].screen,
		   panel = mak4_at(windows_copy, i);
		id artwork, rv;
		struct mak4_panel_config slot_cfg = base_cfg;
		struct mak4_surface surf, docked_surf, float_surf;
		struct mak4_panel_shadow shadow = { 0 };
		CGRect screen_frame, frame;
		CGFloat scale;
		int is_floating_desktop, is_animated, gap;
		double pose;
		struct panel_bg_slot *slot = &new_slots[i];

		if (!screen || !panel) {
			err_msg = STR("Missing screen or panel host window");
			goto fail;
		}
		screen_frame = MSG(CGRect, screen, "frame");
		scale = MSG(CGFloat, screen, "backingScaleFactor");
		if (scale <= 0)
			scale = 1.0;
		if (targets[i].fullscreen) {
			pose = 0.0;
		} else {
			pose = i < s->pose_count ? s->poses[i] : shared;
			pose = pose < 0.0 ? 0.0 : pose > 1.0 ? 1.0 : pose;
		}
		bg_floatingness = pose;

		is_floating_desktop =
			base_cfg.floating && !targets[i].fullscreen;
		is_animated = is_floating_desktop && integrated;
		normalize_slot_cfg(&slot_cfg, targets[i].fullscreen != 0,
		                   integrated, pose);
		surf = mak4_surface_lcfg(slot_cfg, screen_frame,
		                         fixed_margins);
		frame = shadow_frame(surf, have_shadow, &tiles, &shadow);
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
					             have_shadow, &tiles,
					             NULL));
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
		if (!CGRectEqualToRect(MSG(CGRect, panel, "frame"), frame))
			MV2(panel, "setFrame:display:", CGRect, frame, BOOL,
			    NO);
		MV1(artwork, "setFrame:", CGRect,
		    MSG(CGRect, MID(panel, "contentView"), "bounds"));
		rv = MSG1(id, CLS("NSValue"), "valueWithRect:", CGRect,
		          mak4_panel_bg_coverage_region(
				  config, screen, targets[i].fullscreen != 0));
		MV1(new_regions, "addObject:", id, rv);

		if (is_animated) {
			struct mak4_panel_config ep = base_cfg;

			ep.floatingness = 0.0;
			docked_surf = mak4_surface_lcfg(ep, screen_frame,
			                                fixed_margins);
			ep.floatingness = 1.0;
			float_surf = mak4_surface_lcfg(ep, screen_frame,
			                               fixed_margins);
		} else {
			docked_surf = surf;
			float_surf = surf;
		}

		slot->config = slot_cfg;
		slot->fixed = fixed_margins;
		slot->screen_frame = screen_frame;
		slot->base_frame = frame;
		slot->scale = scale;
		slot->floating = is_animated;
		slot->fullscreen = targets[i].fullscreen != 0;
		slot->strength = strength;
		slot->noise = blur.noise;
		slot->contrast = blur.contrast;
		slot->pose = pose;

		if (assets) {
			int stretch = MSG(CGFloat, panel,
			                  "backingScaleFactor") == scale;

			errbuf[0] = '\0';
			if (!(slot->frame_assets = mak4_panel_assets_retain(
				      assets, loc, errbuf, sizeof(errbuf))) ||
			    !validate_slot_layout(slot->frame_assets,
			                          &docked_surf, errbuf,
			                          sizeof(errbuf)) ||
			    (is_animated &&
			     !validate_slot_layout(slot->frame_assets,
			                           &float_surf, errbuf,
			                           sizeof(errbuf)))) {
				char msg[320];

				snprintf(msg, sizeof(msg),
				         "Cannot render panel artwork: %s",
				         errbuf);
				err_msg = STR(msg);
				goto fail;
			}
			slot->docked_mask = reuse_slot_mask(
				new_slots, i, windows_copy, stretch, scale, 0,
				&docked_surf);
			if (!slot->docked_mask &&
			    !(slot->docked_mask = build_mask(panel, assets,
			                                     loc, &docked_surf,
			                                     scale, &err_msg)))
				goto fail;
			if (is_animated) {
				slot->floating_mask = reuse_slot_mask(
					new_slots, i, windows_copy, stretch,
					scale, 1, &float_surf);
				if (!slot->floating_mask &&
				    !(slot->floating_mask = build_mask(
					      panel, assets, loc, &float_surf,
					      scale, &err_msg)))
					goto fail;
			}
			if (have_opaque) {
				char oerr[256] = "";

				slot->opaque_assets = mak4_panel_assets_retain(
					opaque_dir, loc, oerr, sizeof(oerr));
				if (slot->opaque_assets &&
				    (!validate_slot_layout(slot->opaque_assets,
				                           &docked_surf, oerr,
				                           sizeof(oerr)) ||
				     (is_animated &&
				      !validate_slot_layout(
					      slot->opaque_assets, &float_surf,
					      oerr, sizeof(oerr))))) {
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
			apply_slot_pose(&new_slots[i],
			                mak4_at(windows_copy, i),
			                new_slots[i].pose, &tiles, have_shadow,
			                fallback_color, 1);
		mak4_tx_commit();
	}

	release_slots(s);
	s->slots = new_slots;
	s->slot_count = count;
	if (s->windows)
		CFRelease(s->windows);
	s->windows = windows_copy;
	if (s->regions)
		CFRelease(s->regions);
	s->regions = new_regions;
	free(s->targets);
	s->targets = new_targets;
	s->target_cap = count;
	s->target_count = count;
	free(s->base_frames);
	s->base_frames = new_base_frames;
	s->base_frame_count = count;
	mak4_panel_shadow_release(&s->shadow_tiles);
	s->shadow_tiles = tiles;
	s->have_shadow = have_shadow;
	if (s->fallback_color)
		CGColorRelease(s->fallback_color);
	s->fallback_color = fallback_color;
	bg_floatingness = shared;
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
	free(new_targets);
	free(new_base_frames);
	if (windows_copy)
		CFRelease(windows_copy);
	if (new_regions)
		CFRelease(new_regions);
	CGColorRelease(fallback_color);
	bg_floatingness = shared;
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
	if (!poses || count != s->slot_count ||
	    count != mak4_count(s->windows))
		return NO;
	bg_set_poses(self, NULL, poses, count);
	for (i = 0; i < count; i++) {
		double pose = s->slots[i].fullscreen ? 0.0 :
		              poses[i] < 0.0         ? 0.0 :
		              poses[i] > 1.0         ? 1.0 :
		                                       poses[i];

		if (fabs(s->slots[i].pose - pose) < 1e-6 &&
		    s->slots[i].endpoint_kind >= 0)
			continue;
		if (!began) {
			mak4_tx_begin();
			began = 1;
		}
		apply_slot_pose(&s->slots[i], mak4_at(s->windows, i), pose,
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
	s->have_shadow = 0;
	s->have_theme = 0;
	if (s->fallback_color) {
		CGColorRelease(s->fallback_color);
		s->fallback_color = NULL;
	}
	for (i = 0, n = mak4_count(s->windows); i < n; i++)
		if ((view = content_in_panel(mak4_at(s->windows, i))))
			MV(view, "removeFromSuperview");
	MV(s->windows, "removeAllObjects");
	MV(s->regions, "removeAllObjects");
	s->target_count = 0;
	s->base_frame_count = 0;
}

static double
bg_panel_opacity(id self, SEL cmd)
{
	struct bg_data *s = bg_state(self);
	id layers;

	(void)cmd;
	if (!mak4_count(s->windows) ||
	    mak4_count(s->windows) != mak4_count(s->regions))
		return 0.0;
	layers = panel_layers(mak4_at(s->windows, 0));
	if (mak4_count(layers) < MAK4_PANEL_BG_SHADOW_LAYERS + 2)
		return 0.0;
	return MSG(float, mak4_at(layers, MAK4_PANEL_BG_SHADOW_LAYERS + 1),
	           "opacity");
}

static Class
init_bg_class(void *stub, uintptr_t arg)
{
	static const struct {
		const char *name;
		IMP imp;
		const char *enc;
	} methods[] = {
		{ "init", (IMP)bg_init, NULL },
		{ "dealloc", (IMP)bg_dealloc, NULL },
		{ "windows", (IMP)bg_windows, "@@:" },
		{ "regions", (IMP)bg_regions, "@@:" },
		{ "targetCount", (IMP)bg_target_count, "Q@:" },
		{ "spaceTargets", (IMP)bg_space_targets, "^v@:" },
		{ "addTarget:", (IMP)bg_add_target, "v@:^v" },
		{ "baseFrameAtIndex:", (IMP)bg_base_frame_at,
		  "{CGRect={CGPoint=dd}{CGSize=dd}}@:Q" },
		{ "panelFrameAtIndex:", (IMP)bg_panel_frame_at,
		  "{CGRect={CGPoint=dd}{CGSize=dd}}@:Q" },
		{ "setPoses:count:", (IMP)bg_set_poses, "v@:^dQ" },
		{ "updatePoses:count:", (IMP)bg_update_poses, "B@:^dQ" },
		{ "contentInPanel:", (IMP)bg_content_in_panel, "@@:@" },
		{ "updateWithConfig:targets:count:hosts:updateAppearance:"
		  "error:",
		  (IMP)bg_update_with_config, "B@:@^vQ@B^@" },
		{ "applyAppearance:", (IMP)bg_apply_appearance, "v@:@" },
		{ "applyAppearance:coverage:indices:covered:animate:",
		  (IMP)bg_apply_appearance_full, "v@:@@@?B" },
		{ "clear", (IMP)bg_clear, "v@:" },
		{ "panelOpacity", (IMP)bg_panel_opacity, "d@:" },
	};
	Class type, meta;
	size_t i;

	(void)stub;
	(void)arg;
	if (bg_class)
		return bg_class;
	if ((type = objc_lookUpClass("MAK4PanelBackground"))) {
		bg_offset = ivar_getOffset(
			class_getInstanceVariable(type, "data"));
		bg_class = type;
		return type;
	}
	type = objc_allocateClassPair(objc_getClass("NSObject"),
	                              "MAK4PanelBackground", 0);
	if (!type)
		return Nil;
	meta = object_getClass((id)type);
	if (!mak4_class_ivar(type, "data", sizeof(struct bg_data),
	                     "{Mak4PanelBackground=}") ||
	    !mak4_class_method(meta, "coverage:", (IMP)bg_coverage, "@@:@")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	for (i = 0; i < LEN(methods); i++) {
		if (!mak4_class_method(type, methods[i].name, methods[i].imp,
		                       methods[i].enc)) {
			objc_disposeClassPair(type);
			return Nil;
		}
	}
	objc_registerClassPair(type);
	bg_offset = ivar_getOffset(class_getInstanceVariable(type, "data"));
	bg_class = type;
	return type;
}

id
mak4_panel_bg_create(void)
{
	Class cls = init_bg_class(NULL, 0);
	id obj;

	if (!cls || !(obj = MID(MID((id)cls, "alloc"), "init")))
		return nil;
	return MID(obj, "autorelease");
}

const struct objc_class_stub mak4_panel_bg_stub __asm(
	"_OBJC_CLASS_$_MAK4PanelBackground") = { 1, init_bg_class };
