/*
 * Popup material replacement for macOS 27 (26B131): intercept native CoreUI
 * (NSVisualEffectViewCoreUIImpl) and glass (NSGlassEffectView) construction
 * and update on popup windows, substituting an owned CABackdropLayer blur and
 * tinted fill CALayer without mutating CAChameleonLayer.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <string.h>

#include "../objc.h"
#include "popup-material.h"

#define STATUSLEVEL 25
#define BEHINDWINDOW 0

extern id NSApp;

struct params {
	long long material, blending;
	double radius;
	unsigned char flags[8];
};

static int active;
static CGColorRef fill;
static float opacity;
static id tracked; /* weak view -> [CABackdropLayer, CALayer fill] */

static Class coreui_cls, vev_cls, glass_cls, glass_win_cls;
static Class popup_win_cls, status_bar_cls, scene_win_cls;
static Class replicant_win_cls, display_item_cls;
static Ivar vev_impl_iv, glass_eff_iv, glass_holder_iv;

static Method coreui_update_m, coreui_react_m;
static Method glass_layout_m, glass_moved_m;
static IMP orig_coreui_update, orig_coreui_react;
static IMP orig_glass_layout, orig_glass_moved;

static void (*coreui_update_fn)(id, SEL, id, struct params);
static void (*coreui_react_fn)(id, SEL, BOOL);
static void (*glass_layout_fn)(id, SEL);
static void (*glass_moved_fn)(id, SEL);

static int
symbol_uuid(const void *symbol, const uint8_t expected[16])
{
	Dl_info info;
	const struct mach_header_64 *header;
	const unsigned char *cursor;
	struct load_command command;
	struct uuid_command uuid;
	size_t remaining;
	uint32_t i;
	int found = 0;

	symbol = ptrauth_strip((void *)symbol, ptrauth_key_function_pointer);
	if (!symbol || !dladdr(symbol, &info) || !info.dli_fbase)
		return 0;
	header = info.dli_fbase;
	if (header->magic != MH_MAGIC_64)
		return 0;
	cursor = (const unsigned char *)header + sizeof(*header);
	remaining = header->sizeofcmds;
	for (i = 0; i < header->ncmds; i++) {
		if (remaining < sizeof(command))
			return 0;
		memcpy(&command, cursor, sizeof(command));
		if (command.cmdsize < sizeof(command) ||
		    command.cmdsize > remaining || command.cmdsize % 8)
			return 0;
		if (command.cmd == LC_UUID) {
			if (found || command.cmdsize != sizeof(uuid))
				return 0;
			memcpy(&uuid, cursor, sizeof(uuid));
			if (memcmp(uuid.uuid, expected, sizeof(uuid.uuid)))
				return 0;
			found = 1;
		}
		cursor += command.cmdsize;
		remaining -= command.cmdsize;
	}
	return found && !remaining;
}

static Method
checked_method(Class type, const char *name, const char *enc,
               const uint8_t uuid[16])
{
	Method m;
	const char *actual;

	if (!type)
		return NULL;
	m = class_getInstanceMethod(type, sel_registerName(name));
	if (!m)
		return NULL;
	actual = method_getTypeEncoding(m);
	if (!actual || strcmp(actual, enc))
		return NULL;
	if (uuid &&
	    !symbol_uuid((const void *)method_getImplementation(m), uuid))
		return NULL;
	return m;
}

static int
admit(void)
{
	static const uint8_t appkit[16] = { 0x84, 0xd3, 0x42, 0x9a, 0x07, 0x5d,
	                                    0x36, 0x6d, 0x95, 0xd1, 0x36, 0xb2,
	                                    0xd4, 0x4e, 0x8b, 0x5d };
	static const uint8_t quartzcore[16] = { 0x65, 0x64, 0xb2, 0x06,
	                                        0x08, 0x13, 0x35, 0xd3,
	                                        0xbd, 0xb4, 0x91, 0xa2,
	                                        0x7b, 0x73, 0x41, 0x90 };
	Class bd;
	Method m_update, m_react, m_layout, m_moved;

	if (coreui_update_m && coreui_react_m && glass_layout_m &&
	    glass_moved_m)
		return 1;
	vev_cls = objc_getClass("NSVisualEffectView");
	coreui_cls = objc_getClass("NSVisualEffectViewCoreUIImpl");
	glass_cls = objc_getClass("NSGlassEffectView");
	glass_win_cls = objc_getClass("AppKit._NSGlassEffectWindow");
	popup_win_cls = objc_getClass("NSPopupMenuWindow");
	status_bar_cls = objc_getClass("NSStatusBarWindow");
	scene_win_cls = objc_getClass("AppKit.NSHostedViewSceneWindow");
	replicant_win_cls = objc_getClass("NSMenuBarReplicantWindow");
	display_item_cls =
		objc_getClass("MenuBarCore.DisplayItemAppKitWindow");
	bd = objc_getClass("CABackdropLayer");
	if (!vev_cls || !coreui_cls || !glass_cls || !bd || !popup_win_cls)
		return 0;
	vev_impl_iv = class_getInstanceVariable(vev_cls, "_impl");
	glass_eff_iv =
		class_getInstanceVariable(glass_cls, "_effectsViewIfExists");
	glass_holder_iv =
		class_getInstanceVariable(glass_cls, "_contentHolderView");
	if (!vev_impl_iv || !ivar_getTypeEncoding(vev_impl_iv) ||
	    strcmp(ivar_getTypeEncoding(vev_impl_iv),
	           "@\"NSObject<NSVisualEffectViewImpl>\"") ||
	    !glass_eff_iv || !glass_holder_iv)
		return 0;
	if (!checked_method(bd, "setWindowServerAware:", "v20@0:8B16",
	                    quartzcore) ||
	    !checked_method(bd, "setGroupNamespace:", "v24@0:8@16",
	                    quartzcore))
		return 0;
	m_update =
		checked_method(coreui_cls, "updateLayer:withParameters:",
		               "v56@0:8@16{?=qqdb1b1b1b1b1b1b1b1}24", appkit);
	m_react = checked_method(coreui_cls,
	                         "reactToMaterialChangeDiscardingLayers:",
	                         "v20@0:8B16", appkit);
	m_layout = checked_method(glass_cls, "layout", "v16@0:8", appkit);
	m_moved = checked_method(glass_cls, "viewDidMoveToWindow", "v16@0:8",
	                         appkit);
	if (!m_update || !m_react || !m_layout || !m_moved ||
	    !checked_method(coreui_cls, "visualEffectView", "@16@0:8", NULL) ||
	    !checked_method(glass_cls, "cornerRadius", "d16@0:8", NULL))
		return 0;
	coreui_update_m = m_update;
	coreui_react_m = m_react;
	glass_layout_m = m_layout;
	glass_moved_m = m_moved;
	return 1;
}

static int
popup_window(id win)
{
	id proxied;
	SEL sel;

	if (!win)
		return 0;
	if (glass_win_cls &&
	    MSG1(BOOL, win, "isKindOfClass:", Class, glass_win_cls)) {
		sel = sel_registerName("_orderingProxiedWindow");
		if (MSG1(BOOL, win, "respondsToSelector:", SEL, sel)) {
			proxied = ((id (*)(id, SEL))objc_msgSend)(win, sel);
			if (proxied && proxied != win)
				return popup_window(proxied);
		}
		return MSG(long, win, "level") >= STATUSLEVEL;
	}
	if ((status_bar_cls &&
	     MSG1(BOOL, win, "isKindOfClass:", Class, status_bar_cls)) ||
	    (scene_win_cls &&
	     MSG1(BOOL, win, "isKindOfClass:", Class, scene_win_cls)) ||
	    (replicant_win_cls &&
	     MSG1(BOOL, win, "isKindOfClass:", Class, replicant_win_cls)) ||
	    (display_item_cls &&
	     MSG1(BOOL, win, "isKindOfClass:", Class, display_item_cls)))
		return 0;
	if (popup_win_cls &&
	    MSG1(BOOL, win, "isKindOfClass:", Class, popup_win_cls))
		return 0;
	return MSG(long, win, "level") >= STATUSLEVEL;
}

static void
transaction(int begin)
{
	id ca = CLS("CATransaction");

	if (begin) {
		MSG(void, ca, "begin");
		MSG1(void, ca, "setDisableActions:", BOOL, YES);
	} else {
		MSG(void, ca, "commit");
	}
}

static id
blur_filters(void)
{
	id list, filter;
	Class cls = objc_getClass("CAFilter");

	if (!cls)
		return nil;
	filter = MSG1(id, (id)cls, "filterWithType:", id, STR("gaussianBlur"));
	if (!filter)
		return nil;
	MSG2(void, filter, "setValue:forKey:", id,
	     MSG1(id, CLS("NSNumber"), "numberWithDouble:", double, 15.0), id,
	     STR("inputRadius"));
	MSG2(void, filter, "setValue:forKey:", id,
	     MSG1(id, CLS("NSNumber"), "numberWithBool:", BOOL, YES), id,
	     STR("inputNormalizeEdges"));
	list = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, filter);
	return list;
}

static id
create_pair(void)
{
	id bd, tint, group, filters;
	id pair[2];
	SEL groupsel = sel_registerName("_behindWindowBackdropGroupName");

	bd = MSG(id, CLS("CABackdropLayer"), "layer");
	tint = MSG(id, CLS("CALayer"), "layer");
	if (!bd || !tint)
		return nil;
	MSG1(void, bd, "setName:", id, STR("mak4.popup.backdrop"));
	if (vev_cls &&
	    MSG1(BOOL, (id)vev_cls, "respondsToSelector:", SEL, groupsel)) {
		group = ((id (*)(id, SEL))objc_msgSend)((id)vev_cls, groupsel);
		if (group)
			MSG1(void, bd, "setGroupName:", id, group);
	}
	MSG1(void, bd, "setGroupNamespace:", id,
	     STR("hostingNamespacedContext"));
	MSG1(void, bd, "setWindowServerAware:", BOOL, YES);
	MSG1(void, bd, "setScale:", double, 1.0);
	MSG1(void, bd, "setMarginWidth:", double, 0.0);
	if ((filters = blur_filters()))
		MSG1(void, bd, "setFilters:", id, filters);
	MSG1(void, bd, "setMasksToBounds:", BOOL, YES);
	MSG1(void, tint, "setName:", id, STR("mak4.popup.fill"));
	MSG1(void, tint, "setMasksToBounds:", BOOL, YES);
	pair[0] = bd;
	pair[1] = tint;
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, pair,
	            unsigned long, 2);
}

static void
place(id view, id layer, double radius, int continuous)
{
	id pair, bd, tint, subs, curve;
	CGRect bounds;

	if (!active || !fill || !view || !layer || !tracked)
		return;
	if (!(pair = MSG1(id, tracked, "objectForKey:", id, view))) {
		if (!(pair = create_pair()))
			return;
		MSG2(void, tracked, "setObject:forKey:", id, pair, id, view);
	}
	bd = mak4_at(pair, 0);
	tint = mak4_at(pair, 1);
	bounds = MSG(CGRect, layer, "bounds");
	curve = STR(continuous ? "continuous" : "circular");
	transaction(1);
	MSG1(void, bd, "setFrame:", CGRect, bounds);
	MSG1(void, bd, "setCornerRadius:", CGFloat, (CGFloat)radius);
	MSG1(void, bd, "setCornerCurve:", id, curve);
	MSG1(void, tint, "setFrame:", CGRect, bounds);
	MSG1(void, tint, "setCornerRadius:", CGFloat, (CGFloat)radius);
	MSG1(void, tint, "setCornerCurve:", id, curve);
	MSG1(void, tint, "setBackgroundColor:", CGColorRef, fill);
	MSG1(void, tint, "setOpacity:", float, opacity);
	subs = MSG(id, layer, "sublayers");
	if (mak4_count(subs) < 1 || mak4_at(subs, 0) != bd)
		MSG2(void, layer, "insertSublayer:atIndex:", id, bd, unsigned,
		     0);
	subs = MSG(id, layer, "sublayers");
	if (mak4_count(subs) < 2 || mak4_at(subs, 1) != tint)
		MSG2(void, layer, "insertSublayer:atIndex:", id, tint,
		     unsigned, 1);
	transaction(0);
}

static void
apply_glass(id gv)
{
	id eff, holder, layer;
	double radius;

	if (!active || !fill || !gv)
		return;
	eff = glass_eff_iv ? object_getIvar(gv, glass_eff_iv) : nil;
	if (eff && MSG(id, eff, "superview") == gv)
		MSG(void, eff, "removeFromSuperview");
	holder = glass_holder_iv ? object_getIvar(gv, glass_holder_iv) : nil;
	if (holder) {
		MSG1(void, holder, "setFrame:", CGRect,
		     MSG(CGRect, gv, "bounds"));
		MSG1(void, holder, "setHidden:", BOOL, NO);
		MSG1(void, holder, "setAlphaValue:", CGFloat, 1.0);
	}
	if (!(layer = MSG(id, gv, "layer"))) {
		MSG1(void, gv, "setWantsLayer:", BOOL, YES);
		layer = MSG(id, gv, "layer");
	}
	if (!layer)
		return;
	radius = ((double (*)(id, SEL))objc_msgSend)(
		gv, sel_registerName("cornerRadius"));
	place(gv, layer, radius, 1);
}

static void
hook_coreui_update(id self, SEL cmd, id layer, struct params p)
{
	id view = MSG(id, self, "visualEffectView");

	if (active && fill && object_getClass(self) == coreui_cls && view &&
	    layer && p.blending == BEHINDWINDOW &&
	    popup_window(MSG(id, view, "window"))) {
		if (!MSG1(id, tracked, "objectForKey:", id, view) &&
		    coreui_react_fn)
			coreui_react_fn(self,
			                sel_registerName("reactToMaterialChang"
			                                 "eDiscardingLayers:"),
			                YES);
		place(view, layer, p.radius, (p.flags[0] & 0x10) != 0);
		return;
	}
	if (coreui_update_fn)
		coreui_update_fn(self, cmd, layer, p);
}

static void
hook_coreui_react(id self, SEL cmd, BOOL discard)
{
	id view = MSG(id, self, "visualEffectView"), layer;
	SEL rsel = sel_registerName("_materialCornerRadius");
	double radius = 0;

	if (active && fill && object_getClass(self) == coreui_cls && view &&
	    MSG(long, view, "blendingMode") == BEHINDWINDOW &&
	    popup_window(MSG(id, view, "window"))) {
		if (coreui_react_fn)
			coreui_react_fn(self, cmd, YES);
		if ((layer = MSG(id, view, "layer"))) {
			if (MSG1(BOOL, view, "respondsToSelector:", SEL, rsel))
				radius = ((double (*)(id, SEL))objc_msgSend)(
					view, rsel);
			place(view, layer, radius, 1);
		}
		return;
	}
	if (coreui_react_fn)
		coreui_react_fn(self, cmd, discard);
}

static void
hook_glass_moved(id self, SEL cmd)
{
	if (glass_moved_fn)
		glass_moved_fn(self, cmd);
	if (active && fill && popup_window(MSG(id, self, "window")))
		apply_glass(self);
}

static void
hook_glass_layout(id self, SEL cmd)
{
	if (active && fill && popup_window(MSG(id, self, "window"))) {
		apply_glass(self);
		return;
	}
	if (glass_layout_fn)
		glass_layout_fn(self, cmd);
}

static void
scan_view(id view)
{
	id subviews, impl;
	unsigned long i, n;

	if (!view)
		return;
	if (glass_cls &&
	    MSG1(BOOL, view, "isKindOfClass:", Class, glass_cls)) {
		apply_glass(view);
	} else if (vev_cls &&
	           MSG1(BOOL, view, "isKindOfClass:", Class, vev_cls) &&
	           MSG(long, view, "blendingMode") == BEHINDWINDOW) {
		impl = object_getIvar(view, vev_impl_iv);
		if (impl && object_getClass(impl) == coreui_cls)
			MSG(void, view, "updateLayer");
	}
	subviews = MSG(id, view, "subviews");
	n = mak4_count(subviews);
	for (i = 0; i < n; i++)
		scan_view(mak4_at(subviews, i));
}

static void
scan_window(id win)
{
	id content, root, children;
	unsigned long i, n;

	if (!win)
		return;
	if (popup_window(win) && (content = MSG(id, win, "contentView"))) {
		root = MSG(id, content, "superview");
		scan_view(root ? root : content);
	}
	children = MSG(id, win, "childWindows");
	n = mak4_count(children);
	for (i = 0; i < n; i++)
		scan_window(mak4_at(children, i));
}

static void
refresh_tracked(void)
{
	id keys, view, pair, tint;
	unsigned long i, n;

	if (!tracked || !fill)
		return;
	keys = MSG(id, MSG(id, tracked, "keyEnumerator"), "allObjects");
	n = mak4_count(keys);
	if (!n)
		return;
	transaction(1);
	for (i = 0; i < n; i++) {
		view = mak4_at(keys, i);
		pair = MSG1(id, tracked, "objectForKey:", id, view);
		if (!pair || mak4_count(pair) < 2)
			continue;
		tint = mak4_at(pair, 1);
		MSG1(void, tint, "setBackgroundColor:", CGColorRef, fill);
		MSG1(void, tint, "setOpacity:", float, opacity);
	}
	transaction(0);
}

void
mak4_popup_material_ensure(void)
{
	id windows;
	unsigned long i, n;

	if (!active || !fill)
		return;
	refresh_tracked();
	if (!NSApp)
		return;
	windows = MSG(id, NSApp, "windows");
	n = mak4_count(windows);
	for (i = 0; i < n; i++)
		scan_window(mak4_at(windows, i));
}

void
mak4_popup_material_install(double r, double g, double b, double alpha)
{
	CGColorRef next;

	next = CGColorCreateSRGB(r, g, b, 1);
	if (!next)
		return;
	if (fill)
		CGColorRelease(fill);
	fill = next;
	opacity = (float)alpha;
	if (active) {
		mak4_popup_material_ensure();
		return;
	}
	if (!admit()) {
		CGColorRelease(fill);
		fill = NULL;
		return;
	}
	tracked = MSG(
		id, MSG(id, CLS("NSMapTable"), "weakToStrongObjectsMapTable"),
		"retain");
	orig_coreui_update = method_setImplementation(coreui_update_m,
	                                              (IMP)hook_coreui_update);
	coreui_update_fn =
		(void (*)(id, SEL, id, struct params))orig_coreui_update;
	orig_coreui_react = method_setImplementation(coreui_react_m,
	                                             (IMP)hook_coreui_react);
	coreui_react_fn = (void (*)(id, SEL, BOOL))orig_coreui_react;
	orig_glass_layout = method_setImplementation(glass_layout_m,
	                                             (IMP)hook_glass_layout);
	glass_layout_fn = (void (*)(id, SEL))orig_glass_layout;
	orig_glass_moved =
		method_setImplementation(glass_moved_m, (IMP)hook_glass_moved);
	glass_moved_fn = (void (*)(id, SEL))orig_glass_moved;
	active = 1;
	mak4_popup_material_ensure();
}

static void
unhook(Method *slot, IMP *saved, IMP ours)
{
	if (!*slot || method_getImplementation(*slot) != ours)
		return;
	method_setImplementation(*slot, *saved);
	*slot = NULL;
	*saved = NULL;
}

void
mak4_popup_material_remove(void)
{
	id keys, view, pair, eff;
	unsigned long i, n;

	active = 0;
	unhook(&coreui_update_m, &orig_coreui_update, (IMP)hook_coreui_update);
	unhook(&coreui_react_m, &orig_coreui_react, (IMP)hook_coreui_react);
	unhook(&glass_layout_m, &orig_glass_layout, (IMP)hook_glass_layout);
	unhook(&glass_moved_m, &orig_glass_moved, (IMP)hook_glass_moved);
	if (!coreui_update_m)
		coreui_update_fn = NULL;
	if (!coreui_react_m)
		coreui_react_fn = NULL;
	if (!glass_layout_m)
		glass_layout_fn = NULL;
	if (!glass_moved_m)
		glass_moved_fn = NULL;
	if (tracked) {
		keys = MSG(id, MSG(id, tracked, "keyEnumerator"),
		           "allObjects");
		n = mak4_count(keys);
		transaction(1);
		for (i = 0; i < n; i++) {
			view = mak4_at(keys, i);
			pair = MSG1(id, tracked, "objectForKey:", id, view);
			if (!pair)
				continue;
			MSG(void, mak4_at(pair, 0), "removeFromSuperlayer");
			MSG(void, mak4_at(pair, 1), "removeFromSuperlayer");
		}
		transaction(0);
		for (i = 0; i < n; i++) {
			view = mak4_at(keys, i);
			if (glass_cls && MSG1(BOOL, view, "isKindOfClass:",
			                      Class, glass_cls)) {
				eff = glass_eff_iv ?
				              object_getIvar(view,
				                             glass_eff_iv) :
				              nil;
				if (eff && !MSG(id, eff, "superview"))
					MSG1(void, view, "addSubview:", id,
					     eff);
				MSG1(void, view, "setNeedsLayout:", BOOL, YES);
			} else if (vev_cls &&
			           MSG1(BOOL, view, "isKindOfClass:", Class,
			                vev_cls)) {
				MSG1(void, view, "setNeedsDisplay:", BOOL,
				     YES);
				if (MSG(id, view, "window"))
					MSG(void, view, "updateLayer");
			}
		}
		MSG(void, tracked, "release");
		tracked = 0;
	}
	if (fill)
		CGColorRelease(fill);
	fill = NULL;
}

int
mak4_popup_material_clear(void)
{
	return !active && !tracked && !fill && !coreui_update_m &&
	       !coreui_react_m && !glass_layout_m && !glass_moved_m;
}
