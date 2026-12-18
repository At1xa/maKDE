/* System Tray active item highlight (Plasma CurrentItemHighLight). */
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../dock/frame.h"
#include "../objc.h"
#include "tray-highlight.h"
#include "view-util.h"

extern const id kCAGravityResize;

struct mkd_tray_highlight {
	id layer;
	struct mkd_frame_assets *assets;
	CGImageRef image;
	char *dir, prefix[32];
	double scale, img_w, img_h;
	CGRect rect;
	int top, active;
};

static id
timing_fn(float x1, float y1, float x2, float y2)
{
	return MSG4(id, CLS("CAMediaTimingFunction"),
	            "functionWithControlPoints::::", float, x1, float, y1,
	            float, x2, float, y2);
}

static void
add_basic_anim(id layer, const char *keypath, const char *anim_key, id from,
               id to, double dur, id timing)
{
	id an = MSG1(id, CLS("CABasicAnimation"), "animationWithKeyPath:", id,
	             STR(keypath));

	if (!an)
		return;
	MV1(an, "setFromValue:", id, from);
	MV1(an, "setToValue:", id, to);
	MV1(an, "setDuration:", double, dur);
	if (timing)
		MV1(an, "setTimingFunction:", id, timing);
	MV2(layer, "addAnimation:forKey:", id, an, id, STR(anim_key));
}

static void
drop_image(struct mkd_tray_highlight *h)
{
	if (h->image) {
		CGImageRelease(h->image);
		h->image = NULL;
	}
	h->img_w = 0.0;
	h->img_h = 0.0;
}

static void
drop_assets(struct mkd_tray_highlight *h)
{
	drop_image(h);
	if (h->assets) {
		mkd_frame_assets_close(h->assets);
		h->assets = NULL;
	}
	h->prefix[0] = '\0';
}

static CGImageRef
ensure_image(struct mkd_tray_highlight *h, double w, double hgt)
{
	static const char *const edges[4] = { "top", "bottom", "left",
	                                      "right" };
	static const unsigned borders[4] = { MKD_BORDER_TOP, MKD_BORDER_BOTTOM,
	                                     MKD_BORDER_LEFT,
	                                     MKD_BORDER_RIGHT };
	char name[96], err[256];
	unsigned found = 0;
	int i;

	if (!h->assets || !h->prefix[0] || w < 1.0 || hgt < 1.0)
		return NULL;
	if (h->image && fabs(h->img_w - w) < 0.25 &&
	    fabs(h->img_h - hgt) < 0.25)
		return h->image;
	drop_image(h);
	for (i = 0; i < 4; i++)
		if (snprintf(name, sizeof(name), "%s-%s", h->prefix,
		             edges[i]) < (int)sizeof(name) &&
		    mkd_frame_assets_find(h->assets, name))
			found |= borders[i];
	h->image = mkd_frame_assets_render_frame(
		h->assets, h->prefix, round(w), round(hgt), h->scale, found,
		err, sizeof(err));
	if (h->image) {
		h->img_w = w;
		h->img_h = hgt;
	}
	return h->image;
}

struct mkd_tray_highlight *
mkd_tray_highlight_new(id host_layer)
{
	struct mkd_tray_highlight *h = calloc(1, sizeof(*h));
	id layer;

	if (!h)
		return NULL;
	layer = mkd_view_make_layer();
	if (!layer) {
		free(h);
		return NULL;
	}
	CFRetain(layer);
	h->layer = layer;
	h->scale = 2.0;
	h->top = 1;
	MV1(layer, "setOpacity:", float, 0.0f);
	MV1(layer, "setHidden:", BOOL, YES);
	MV1(layer, "setZPosition:", CGFloat, -1.0);
	MV1(layer, "setContentsGravity:", id, kCAGravityResize);
	if (host_layer)
		MV2(host_layer, "insertSublayer:atIndex:", id, layer, unsigned,
		    0u);
	return h;
}

void
mkd_tray_highlight_free(struct mkd_tray_highlight *h)
{
	if (!h)
		return;
	drop_assets(h);
	free(h->dir);
	h->dir = NULL;
	if (h->layer) {
		MV(h->layer, "removeAllAnimations");
		MV(h->layer, "removeFromSuperlayer");
		CFRelease(h->layer);
		h->layer = nil;
	}
	free(h);
}

void
mkd_tray_highlight_set_theme(struct mkd_tray_highlight *h,
                             const char *assets_dir, int top, double scale)
{
	const char *cand[2];
	double sc = scale >= 1.5 ? 2.0 : 1.0;
	int t = top != 0;
	int i;

	if (!h)
		return;
	if (h->assets && h->dir && assets_dir && !strcmp(h->dir, assets_dir) &&
	    h->top == t && fabs(h->scale - sc) < 0.01)
		return;
	if (h->dir && assets_dir && !strcmp(h->dir, assets_dir) &&
	    h->top == t && fabs(h->scale - sc) >= 0.01) {
		h->scale = sc;
		drop_image(h);
		if (h->active)
			mkd_tray_highlight_update(h, h->rect, 1, 0);
		return;
	}
	drop_assets(h);
	free(h->dir);
	h->dir = assets_dir && *assets_dir ? strdup(assets_dir) : NULL;
	h->top = t;
	h->scale = sc;
	if (!h->dir)
		return;
	/* System Tray active tab is upside down relative to Task Manager
	 * focus: north-active-tab draws its accent along the bottom edge (top
	 * panel), south-active-tab along the top edge (bottom panel). */
	cand[0] = t ? "north-active-tab" : "south-active-tab";
	cand[1] = "active-tab";
	for (i = 0; i < 2; i++) {
		char err[256];
		struct mkd_frame_assets *a = mkd_frame_assets_open_side(
			h->dir, cand[i], err, sizeof(err));

		if (a) {
			h->assets = a;
			snprintf(h->prefix, sizeof(h->prefix), "%s", cand[i]);
			break;
		}
	}
	if (h->active)
		mkd_tray_highlight_update(h, h->rect, 1, 0);
}

void
mkd_tray_highlight_update(struct mkd_tray_highlight *h, CGRect rect,
                          int active, int animate)
{
	int want = active && !CGRectIsEmpty(rect) && rect.size.width >= 1.0 &&
	           rect.size.height >= 1.0;
	id l, pres, pval, bval;
	CGPoint old_pos, new_pos;
	CGRect old_bnd, new_bnd;
	float cur_op;
	CGImageRef img;

	if (!h || !h->layer)
		return;
	l = h->layer;
	pres = MID(l, "presentationLayer");
	if (!want) {
		if (!h->active) {
			if (!animate && !MB(l, "isHidden")) {
				MV(l, "removeAllAnimations");
				MV1(l, "setHidden:", BOOL, YES);
			}
			return;
		}
		cur_op = MSG(float, pres ? pres : l, "opacity");
		h->active = 0;
		MV1(l, "setOpacity:", float, 0.0f);
		if (animate && cur_op > 0.001f) {
			add_basic_anim(
				l, "opacity", "trayHighlightOpacity",
				mkd_number(cur_op), mkd_number(0.0), 0.10,
				timing_fn(0.55f, 0.055f, 0.675f, 0.19f));
		} else {
			MV(l, "removeAllAnimations");
			MV1(l, "setHidden:", BOOL, YES);
		}
		return;
	}
	img = ensure_image(h, rect.size.width, rect.size.height);
	if (MID(l, "contents") != (id)img)
		MV1(l, "setContents:", id, (id)img);
	MV1(l, "setContentsScale:", CGFloat, h->scale);
	new_pos = CGPointMake(CGRectGetMidX(rect), CGRectGetMidY(rect));
	new_bnd = CGRectMake(0.0, 0.0, rect.size.width, rect.size.height);
	if (!h->active) {
		cur_op = !MB(l, "isHidden") ?
		                 MSG(float, pres ? pres : l, "opacity") :
		                 0.0f;
		MV1(l, "removeAnimationForKey:", id, STR("trayHighlightPos"));
		MV1(l, "removeAnimationForKey:", id, STR("trayHighlightBnd"));
		MV1(l, "setBounds:", CGRect, new_bnd);
		MV1(l, "setPosition:", CGPoint, new_pos);
		MV1(l, "setHidden:", BOOL, NO);
		MV1(l, "setOpacity:", float, 1.0f);
		if (animate && cur_op < 0.999f)
			add_basic_anim(l, "opacity", "trayHighlightOpacity",
			               mkd_number(cur_op), mkd_number(1.0),
			               0.10,
			               timing_fn(0.215f, 0.61f, 0.355f, 1.0f));
		else
			MV1(l, "removeAnimationForKey:", id,
			    STR("trayHighlightOpacity"));
		h->rect = rect;
		h->active = 1;
		return;
	}
	old_pos = MSG(CGPoint, pres ? pres : l, "position");
	old_bnd = MSG(CGRect, pres ? pres : l, "bounds");
	MV1(l, "setBounds:", CGRect, new_bnd);
	MV1(l, "setPosition:", CGPoint, new_pos);
	MV1(l, "setHidden:", BOOL, NO);
	MV1(l, "setOpacity:", float, 1.0f);
	if (animate &&
	    (fabs(old_pos.x - new_pos.x) >= 0.5 ||
	     fabs(old_pos.y - new_pos.y) >= 0.5 ||
	     fabs(old_bnd.size.width - new_bnd.size.width) >= 0.5 ||
	     fabs(old_bnd.size.height - new_bnd.size.height) >= 0.5)) {
		pval = MSG1(id, CLS("NSValue"), "valueWithPoint:", CGPoint,
		            old_pos);
		add_basic_anim(l, "position", "trayHighlightPos", pval,
		               MSG1(id, CLS("NSValue"),
		                    "valueWithPoint:", CGPoint, new_pos),
		               0.20, timing_fn(0.645f, 0.045f, 0.355f, 1.0f));
		bval = MSG1(id, CLS("NSValue"), "valueWithRect:", CGRect,
		            old_bnd);
		add_basic_anim(l, "bounds", "trayHighlightBnd", bval,
		               MSG1(id, CLS("NSValue"),
		                    "valueWithRect:", CGRect, new_bnd),
		               0.20, timing_fn(0.645f, 0.045f, 0.355f, 1.0f));
	} else if (!animate) {
		MV1(l, "removeAnimationForKey:", id, STR("trayHighlightPos"));
		MV1(l, "removeAnimationForKey:", id, STR("trayHighlightBnd"));
	}
	h->rect = rect;
}

id
mkd_tray_highlight_layer(const struct mkd_tray_highlight *h)
{
	return h ? h->layer : nil;
}

const char *
mkd_tray_highlight_prefix(const struct mkd_tray_highlight *h)
{
	return h ? h->prefix : "";
}
