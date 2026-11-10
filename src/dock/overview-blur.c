#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "../inject/calls.h"
#include "../objc.h"
#include "overview-blur.h"

static double tint_r = 0.16, tint_g = 0.18, tint_b = 0.20;
static int overview_installed;
static int overview_active;

static void
remove_underlay(id layer)
{
	id subs = MSG(id, layer, "sublayers");
	unsigned long i, n = subs ? MSG(unsigned long, subs, "count") : 0;
	for (i = n; i > 0; --i) {
		id sub = MSG1(id, subs, "objectAtIndex:", unsigned long, i - 1);
		id name = MSG(id, sub, "name");
		char buf[64];
		if (name && CFGetTypeID((CFTypeRef)name) == CFStringGetTypeID() &&
		    CFStringGetCString((CFStringRef)name, buf, sizeof(buf), kCFStringEncodingUTF8) &&
		    strcmp(buf, "mak4-overview-underlay") == 0) {
			MSG(void, sub, "removeFromSuperlayer");
		}
	}
}

static void
apply_kde_overview(id layer, bool blurred)
{
	MSG(void, CLS("CATransaction"), "begin");
	MSG1(void, CLS("CATransaction"), "setDisableActions:", bool, true);
	remove_underlay(layer);
	if (blurred) {
		id filter = MSG1(id, CLS("CAFilter"), "filterWithType:", id, STR("gaussianBlur"));
		if (filter) {
			id radius = MSG1(id, CLS("NSNumber"), "numberWithDouble:", double, 32.0);
			id yes = MSG1(id, CLS("NSNumber"), "numberWithBool:", bool, true);
			id arr;
			MSG2(void, filter, "setValue:forKey:", id, radius, id, STR("inputRadius"));
			MSG2(void, filter, "setValue:forKey:", id, yes, id, STR("inputNormalizeEdges"));
			arr = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, filter);
			MSG1(void, layer, "setFilters:", id, arr);
		}
		{
			id underlay = MSG(id, CLS("CALayer"), "layer");
			CGRect bounds = MSG(CGRect, layer, "bounds");
			CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
			CGFloat comps[4] = { tint_r, tint_g, tint_b, 1.0 };
			CGColorRef color = cs ? CGColorCreate(cs, comps) : NULL;
			if (cs)
				CGColorSpaceRelease(cs);
			MSG1(void, underlay, "setName:", id, STR("mak4-overview-underlay"));
			MSG1(void, underlay, "setFrame:", CGRect, bounds);
			MSG1(void, underlay, "setOpacity:", float, 0.7f);
			if (color) {
				MSG1(void, underlay, "setBackgroundColor:", CGColorRef, color);
				CGColorRelease(color);
			}
			MSG1(void, layer, "addSublayer:", id, underlay);
		}
	} else {
		MSG1(void, layer, "setFilters:", id, nil);
	}
	MSG(void, CLS("CATransaction"), "commit");
}

static int
has_layer_class(id layer, const char *cls_name, int depth)
{
	id subs, cls;
	unsigned long i, n;

	if (!layer || depth > 5)
		return 0;
	cls = CLS(cls_name);
	if (cls && MSG1(bool, layer, "isKindOfClass:", id, cls))
		return 1;
	subs = MSG(id, layer, "sublayers");
	n = subs ? MSG(unsigned long, subs, "count") : 0;
	for (i = 0; i < n; i++) {
		id sub = MSG1(id, subs, "objectAtIndex:", unsigned long, i);
		if (has_layer_class(sub, cls_name, depth + 1))
			return 1;
	}
	return 0;
}

static void
apply_to_mission_control_contexts(bool active)
{
	id contexts = MSG(id, CLS("CAContext"), "allContexts");
	unsigned long i, n = contexts ? MSG(unsigned long, contexts, "count") : 0;

	for (i = 0; i < n; i++) {
		id ctx = MSG1(id, contexts, "objectAtIndex:", unsigned long, i);
		id layer = MSG(id, ctx, "layer");
		CGRect bounds;

		if (!layer)
			continue;
		bounds = MSG(CGRect, layer, "bounds");
		if (bounds.size.width < 600.0 || bounds.size.height < 400.0)
			continue;
		if (!has_layer_class(layer, "CALayerHost", 0))
			continue;
		apply_kde_overview(layer, active);
	}
}

void
mak4_overview_blur_set_active(int active)
{
	int want = active ? 1 : 0;
	if (!overview_installed)
		return;
	if (!want && !overview_active)
		return;
	overview_active = want;
	dispatch_group_enter(mak4_calls());
	dispatch_async(dispatch_get_main_queue(), ^{
		if (overview_installed && overview_active == want)
			apply_to_mission_control_contexts(want != 0);
		dispatch_group_leave(mak4_calls());
	});
}

int
mak4_overview_blur_install(double r, double g, double b)
{
	if (!class_getClassMethod(objc_getClass("CAContext"),
	    sel_registerName("allContexts")) || !CLS("CALayerHost"))
		return 0;
	tint_r = r;
	tint_g = g;
	tint_b = b;
	overview_installed = 1;
	return 1;
}

void
mak4_overview_blur_remove(void)
{
	if (overview_active) {
		overview_active = 0;
		apply_to_mission_control_contexts(false);
	}
	overview_installed = 0;
}

int
mak4_overview_blur_hooked(void)
{
	return overview_installed;
}
