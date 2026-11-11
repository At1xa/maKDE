#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdlib.h>

#include "../inject/calls.h"
#include "../objc.h"
#include "overview-blur.h"

struct wallpaper {
	id layer;
	id filters;
	id tint;
	struct wallpaper *next;
};

static double tint_r = 0.16, tint_g = 0.18, tint_b = 0.20;
static int overview_installed;
static int overview_active;
static uint64_t generation;
static struct wallpaper *wallpapers;

static int
is_wallpaper(id layer)
{
	id name;

	if (!MSG1(BOOL, layer, "isKindOfClass:", id, CLS("CALayerHost")))
		return 0;
	name = MSG(id, layer, "name");
	return name && CFGetTypeID((CFTypeRef)name) == CFStringGetTypeID() &&
	    CFEqual((CFTypeRef)name, CFSTR("com.apple.wallpaper"));
}

static void
update_tint(struct wallpaper *wallpaper)
{
	CGColorSpaceRef space;
	CGColorRef color;
	CGFloat components[4] = {tint_r, tint_g, tint_b, 1.0};

	space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	color = space ? CGColorCreate(space, components) : NULL;
	if (space)
		CGColorSpaceRelease(space);
	if (color) {
		MSG1(void, wallpaper->tint, "setBackgroundColor:",
		    CGColorRef, color);
		CGColorRelease(color);
	}
	MSG1(void, wallpaper->tint, "setFrame:", CGRect,
	    MSG(CGRect, wallpaper->layer, "bounds"));
}

static void
apply_wallpaper(id layer)
{
	struct wallpaper *wallpaper;
	id filter, radius, yes, filters;

	for (wallpaper = wallpapers; wallpaper; wallpaper = wallpaper->next) {
		if (wallpaper->layer == layer) {
			update_tint(wallpaper);
			return;
		}
	}
	filter = MSG1(id, CLS("CAFilter"), "filterWithType:", id,
	    STR("gaussianBlur"));
	if (!filter || !(wallpaper = calloc(1, sizeof(*wallpaper))))
		return;
	radius = MSG1(id, CLS("NSNumber"), "numberWithDouble:", double, 32.0);
	yes = MSG1(id, CLS("NSNumber"), "numberWithBool:", BOOL, YES);
	MSG2(void, filter, "setValue:forKey:", id, radius, id,
	    STR("inputRadius"));
	MSG2(void, filter, "setValue:forKey:", id, yes, id,
	    STR("inputNormalizeEdges"));
	wallpaper->layer = MSG(id, layer, "retain");
	wallpaper->filters = MSG(id, MSG(id, layer, "filters"), "copy");
	filters = MSG(id, wallpaper->filters, "mutableCopy");
	if (!filters)
		filters = MSG(id, CLS("NSMutableArray"), "new");
	MSG1(void, filters, "addObject:", id, filter);
	MSG1(void, layer, "setFilters:", id, filters);
	MSG(void, filters, "release");
	wallpaper->tint = MSG(id, CLS("CALayer"), "new");
	MSG1(void, wallpaper->tint, "setName:", id,
	    STR("mak4-overview-underlay"));
	MSG1(void, wallpaper->tint, "setOpacity:", float, 0.7f);
	update_tint(wallpaper);
	MSG1(void, layer, "addSublayer:", id, wallpaper->tint);
	wallpaper->next = wallpapers;
	wallpapers = wallpaper;
}

static void
apply_tree(id layer)
{
	id subs;
	unsigned long i, count;

	if (!layer)
		return;
	if (is_wallpaper(layer)) {
		apply_wallpaper(layer);
		return;
	}
	subs = MSG(id, layer, "sublayers");
	count = MSG(unsigned long, subs, "count");
	for (i = 0; i < count; i++)
		apply_tree(MSG1(id, subs, "objectAtIndex:", unsigned long, i));
}

static void
apply_to_mission_control_contexts(int active)
{
	struct wallpaper *wallpaper;
	id contexts, context;
	unsigned long i, count;

	MSG(void, CLS("CATransaction"), "begin");
	MSG1(void, CLS("CATransaction"), "setDisableActions:", BOOL, YES);
	if (active) {
		contexts = MSG(id, CLS("CAContext"), "allContexts");
		count = MSG(unsigned long, contexts, "count");
		for (i = 0; i < count; i++) {
			context = MSG1(id, contexts, "objectAtIndex:",
			    unsigned long, i);
			apply_tree(MSG(id, context, "layer"));
		}
	} else {
		/* A Space's context can disappear before overview exits. */
		while ((wallpaper = wallpapers)) {
			wallpapers = wallpaper->next;
			MSG1(void, wallpaper->layer, "setFilters:",
			    id, wallpaper->filters);
			MSG(void, wallpaper->tint, "removeFromSuperlayer");
			MSG(void, wallpaper->tint, "release");
			MSG(void, wallpaper->filters, "release");
			MSG(void, wallpaper->layer, "release");
			free(wallpaper);
		}
	}
	MSG(void, CLS("CATransaction"), "commit");
}

void
mak4_overview_blur_set_active(int active)
{
	int want = active ? 1 : 0;
	uint64_t pending;

	if (!overview_installed || (!want && !overview_active))
		return;
	overview_active = want;
	pending = ++generation;
	dispatch_group_enter(mak4_calls());
	dispatch_async(dispatch_get_main_queue(), ^{
		if (overview_installed && generation == pending)
			apply_to_mission_control_contexts(want);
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
	generation++;
	overview_active = 0;
	apply_to_mission_control_contexts(0);
	overview_installed = 0;
}

int
mak4_overview_blur_hooked(void)
{
	return overview_installed;
}
