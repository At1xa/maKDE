#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "../inject/calls.h"
#include "../menubar/code-page.h"
#include "../objc.h"
#include "overview-blur.h"

/* Dock arm64e 485B9145-9FF0-3738-B6FD-DC9D9EB50E6C:
 * ExposeSpacesBarController init call site at 0x1001fbd3c:
 *   mov w8, #1; bic w2, w8, w20 -> mov w2, #0 (showSpacesBarOnDemand = false) */
#define SPACES_BAR_ON_DEMAND_ADDR 0x1001fbd40ULL
static const uint8_t dock_uuid[16] = {
	0x48, 0x5b, 0x91, 0x45, 0x9f, 0xf0, 0x37, 0x38,
	0xb6, 0xfd, 0xdc, 0x9d, 0x9e, 0xb5, 0x0e, 0x6c
};
static const uint32_t on_demand_orig[4] = {
	0x52800028, 0x0a340102, 0xd103a3a0, 0xf9005278
};
static const uint32_t on_demand_patched = 0x52800002; /* mov w2, #0 */

static uint32_t *on_demand_site;
static Method blur_method;
static IMP orig_set_blurred;
static Ivar container_ivar, layer_ivar;
static double tint_r = 0.16, tint_g = 0.18, tint_b = 0.20;
static int overview_installed;
static int overview_active;
static uint32_t wallpaper_cids[16];
static size_t wallpaper_cid_count;

static intptr_t
dock_slide(void)
{
	const struct mach_header_64 *hdr =
	    (const struct mach_header_64 *)_dyld_get_image_header(0);
	const uint8_t *p;
	uint32_t i;

	if (!hdr || hdr->magic != MH_MAGIC_64)
		return 0;
	p = (const uint8_t *)(hdr + 1);
	for (i = 0; i < hdr->ncmds; i++) {
		const struct load_command *lc = (const struct load_command *)p;
		if (lc->cmd == LC_UUID && lc->cmdsize >= sizeof(struct uuid_command)) {
			const struct uuid_command *uc = (const struct uuid_command *)lc;
			if (memcmp(uc->uuid, dock_uuid, 16) == 0)
				return _dyld_get_image_vmaddr_slide(0);
			return 0;
		}
		p += lc->cmdsize;
	}
	return 0;
}

static void
patch_spaces_bar_full(void)
{
	intptr_t slide;
	uint32_t *site;
	int kerr = 0;

	if (on_demand_site)
		return;
	slide = dock_slide();
	if (!slide)
		return;
	site = (uint32_t *)(uintptr_t)(SPACES_BAR_ON_DEMAND_ADDR + slide);
	if (memcmp(site - 1, on_demand_orig, sizeof(on_demand_orig)) != 0)
		return;
	if (!mak4_code_page_patch(site, &on_demand_patched, 1, &kerr))
		on_demand_site = site;
}

static void
restore_spaces_bar_full(void)
{
	int kerr = 0;

	if (!on_demand_site)
		return;
	mak4_code_page_patch(on_demand_site, &on_demand_orig[1], 1, &kerr);
	on_demand_site = NULL;
}

static id
wallpaper_layer(id window)
{
	id container, layer;
	if (!window || !container_ivar || !layer_ivar)
		return nil;
	container = object_getIvar(window, container_ivar);
	if (!container)
		return nil;
	layer = object_getIvar(container, layer_ivar);
	if (!layer || !MSG1(bool, layer, "isKindOfClass:", id, CLS("CALayer")))
		return nil;
	return layer;
}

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

static void
hook_set_blurred(id self, SEL cmd, bool blurred)
{
	id layer;
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, bool))orig_set_blurred)(self, cmd, blurred);
	layer = wallpaper_layer(self);
	if (layer)
		apply_kde_overview(layer, blurred);
	dispatch_group_leave(mak4_calls());
}

static void
snapshot_wallpaper_contexts(void)
{
	id contexts = MSG(id, CLS("CAContext"), "allContexts");
	unsigned long i, n = contexts ? MSG(unsigned long, contexts, "count") : 0;

	wallpaper_cid_count = 0;
	for (i = 0; i < n && wallpaper_cid_count < 16; i++) {
		id ctx = MSG1(id, contexts, "objectAtIndex:", unsigned long, i);
		id layer = MSG(id, ctx, "layer");
		CGRect bounds;

		if (!layer)
			continue;
		bounds = MSG(CGRect, layer, "bounds");
		if (bounds.size.width < 600.0 || bounds.size.height < 400.0)
			continue;
		wallpaper_cids[wallpaper_cid_count++] = MSG(uint32_t, ctx, "contextId");
	}
}

static void
apply_to_wallpaper_contexts(bool active)
{
	id contexts = MSG(id, CLS("CAContext"), "allContexts");
	unsigned long i, n = contexts ? MSG(unsigned long, contexts, "count") : 0;
	size_t j;

	for (i = 0; i < n; i++) {
		id ctx = MSG1(id, contexts, "objectAtIndex:", unsigned long, i);
		uint32_t cid = MSG(uint32_t, ctx, "contextId");
		id layer = MSG(id, ctx, "layer");

		if (!layer)
			continue;
		for (j = 0; j < wallpaper_cid_count; j++) {
			if (wallpaper_cids[j] == cid) {
				apply_kde_overview(layer, active);
				break;
			}
		}
	}
}

void
mak4_overview_blur_set_active(int active)
{
	int want = active ? 1 : 0;
	if (!overview_installed || overview_active == want)
		return;
	overview_active = want;
	dispatch_async(dispatch_get_main_queue(), ^{
		dispatch_group_enter(mak4_calls());
		apply_to_wallpaper_contexts(want != 0);
		dispatch_group_leave(mak4_calls());
	});
}

int
mak4_overview_blur_install(double r, double g, double b)
{
	Class win_cls, container_cls;
	Method m;

	tint_r = r;
	tint_g = g;
	tint_b = b;
	overview_installed = 1;
	snapshot_wallpaper_contexts();
	patch_spaces_bar_full();
	if (blur_method && method_getImplementation(blur_method) == (IMP)hook_set_blurred)
		return 1;
	win_cls = objc_getClass("_TtC4Dock22DesktopWallpaperWindow");
	if (!win_cls)
		win_cls = objc_getClass("Dock.DesktopWallpaperWindow");
	container_cls = objc_getClass("_TtC4Dock23WallpaperLayerContainer");
	if (!container_cls)
		container_cls = objc_getClass("Dock.WallpaperLayerContainer");
	if (!win_cls || !container_cls)
		return 0;
	container_ivar = class_getInstanceVariable(win_cls, "wallpaperLayerContainer");
	layer_ivar = class_getInstanceVariable(container_cls, "layer");
	m = class_getInstanceMethod(win_cls, sel_registerName("setBlurredForExpose:"));
	if (!container_ivar || !layer_ivar || !m)
		return 0;
	blur_method = m;
	orig_set_blurred = method_setImplementation(m, (IMP)hook_set_blurred);
	return 1;
}

void
mak4_overview_blur_remove(void)
{
	if (overview_active) {
		overview_active = 0;
		apply_to_wallpaper_contexts(false);
	}
	overview_installed = 0;
	restore_spaces_bar_full();
	if (blur_method && method_getImplementation(blur_method) == (IMP)hook_set_blurred)
		method_setImplementation(blur_method, orig_set_blurred);
	blur_method = NULL;
	orig_set_blurred = NULL;
}

int
mak4_overview_blur_hooked(void)
{
	return blur_method && method_getImplementation(blur_method) == (IMP)hook_set_blurred;
}
