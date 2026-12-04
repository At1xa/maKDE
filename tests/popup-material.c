#define TEST_APPKIT
#include "helpers.h"
#include <math.h>

#include "../src/menubar/popup-material.h"

struct menu_watch {
	id menu;
	Class popup_win_cls;
	Class glass_cls;
	Ivar glass_eff_iv;
	CFAbsoluteTime started;
	int saw_menu_popup;
	int menu_has_owned_layer;
	int glass_count;
	int eff_seen;
	int eff_intact;
};

static int failed;

static void
check(int ok, const char *what)
{
	printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
	failed |= !ok;
}

static id
find_named(id root, const char *name)
{
	id subs, sub, sname, target;
	unsigned long i, n;

	if (!root)
		return nil;
	subs = MSG(id, root, "sublayers");
	n = mak4_count(subs);
	target = STR(name);
	for (i = 0; i < n; i++) {
		sub = mak4_at(subs, i);
		sname = MSG(id, sub, "name");
		if (sname && MSG1(BOOL, sname, "isEqualToString:", id, target))
			return sub;
	}
	return nil;
}

static int
count_chameleon(id root)
{
	Class cls = objc_getClass("CAChameleonLayer");
	id subs;
	unsigned long i, n;
	int count;

	if (!root)
		return 0;
	count = cls && MSG1(BOOL, root, "isKindOfClass:", id, (id)cls) ? 1 : 0;
	subs = MSG(id, root, "sublayers");
	n = mak4_count(subs);
	for (i = 0; i < n; i++)
		count += count_chameleon(mak4_at(subs, i));
	return count;
}

static int
has_named_layer_deep(id layer, const char *name)
{
	id lname, subs;
	unsigned long i, n;

	if (!layer)
		return 0;
	lname = MSG(id, layer, "name");
	if (lname && MSG1(BOOL, lname, "isEqualToString:", id, STR(name)))
		return 1;
	subs = MSG(id, layer, "sublayers");
	n = mak4_count(subs);
	for (i = 0; i < n; i++)
		if (has_named_layer_deep(mak4_at(subs, i), name))
			return 1;
	return 0;
}

static int
view_has_named_layer(id view, const char *name)
{
	id subs;
	unsigned long i, n;

	if (!view)
		return 0;
	if (has_named_layer_deep(MSG(id, view, "layer"), name))
		return 1;
	subs = MSG(id, view, "subviews");
	n = mak4_count(subs);
	for (i = 0; i < n; i++)
		if (view_has_named_layer(mak4_at(subs, i), name))
			return 1;
	return 0;
}

static void
inspect_glass_views(id view, Class glass_cls, Ivar eff_iv, int *glass_count,
                    int *eff_seen, int *eff_intact)
{
	id subs, eff;
	unsigned long i, n;

	if (!view)
		return;
	if (glass_cls &&
	    MSG1(BOOL, view, "isKindOfClass:", id, (id)glass_cls)) {
		(*glass_count)++;
		eff = eff_iv ? object_getIvar(view, eff_iv) : nil;
		if (eff) {
			(*eff_seen)++;
			if (MSG(id, eff, "superview") != view)
				*eff_intact = 0;
		}
	}
	subs = MSG(id, view, "subviews");
	n = mak4_count(subs);
	for (i = 0; i < n; i++)
		inspect_glass_views(mak4_at(subs, i), glass_cls, eff_iv,
		                    glass_count, eff_seen, eff_intact);
}

static id
collect_menu_windows(id popup)
{
	id wins, children, app, all_wins, child, w, proxied;
	Class glass_win_cls = objc_getClass("AppKit._NSGlassEffectWindow");
	SEL proxied_sel = sel_registerName("_orderingProxiedWindow");
	unsigned long i, n;

	wins = MSG(id, CLS("NSMutableArray"), "array");
	if (!popup)
		return wins;
	MSG1(void, wins, "addObject:", id, popup);
	children = MSG(id, popup, "childWindows");
	n = mak4_count(children);
	for (i = 0; i < n; i++) {
		child = mak4_at(children, i);
		if (!MSG1(BOOL, wins, "containsObject:", id, child))
			MSG1(void, wins, "addObject:", id, child);
	}
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	all_wins = MSG(id, app, "windows");
	n = mak4_count(all_wins);
	for (i = 0; i < n; i++) {
		w = mak4_at(all_wins, i);
		if (glass_win_cls &&
		    MSG1(BOOL, w, "isKindOfClass:", id, (id)glass_win_cls) &&
		    MSG1(BOOL, w, "respondsToSelector:", SEL, proxied_sel)) {
			proxied = ((id (*)(id, SEL))objc_msgSend)(w,
			                                          proxied_sel);
			if (proxied == popup &&
			    !MSG1(BOOL, wins, "containsObject:", id, w))
				MSG1(void, wins, "addObject:", id, w);
		}
	}
	return wins;
}

static void
on_menu_timer(CFRunLoopTimerRef timer, void *info)
{
	struct menu_watch *ctx = info;
	void *pool = objc_autoreleasePoolPush();
	id app, all_wins, popups, w, pw, mws, mw, cv, root;
	unsigned long i, n, pi, np, mi, nm;

	if (!ctx->saw_menu_popup) {
		app = MSG(id, CLS("NSApplication"), "sharedApplication");
		all_wins = MSG(id, app, "windows");
		popups = MSG(id, CLS("NSMutableArray"), "array");
		n = mak4_count(all_wins);
		for (i = 0; i < n; i++) {
			w = mak4_at(all_wins, i);
			if (MSG(BOOL, w, "isVisible") && ctx->popup_win_cls &&
			    MSG1(BOOL, w, "isKindOfClass:", id,
			         (id)ctx->popup_win_cls))
				MSG1(void, popups, "addObject:", id, w);
		}
		np = mak4_count(popups);
		if (np > 0) {
			mak4_popup_material_ensure();
			for (pi = 0; pi < np; pi++) {
				pw = mak4_at(popups, pi);
				mws = collect_menu_windows(pw);
				nm = mak4_count(mws);
				for (mi = 0; mi < nm; mi++) {
					mw = mak4_at(mws, mi);
					cv = MSG(id, mw, "contentView");
					root = cv ? MSG(id, cv, "superview") :
					            nil;
					if (!root)
						root = cv;
					if (view_has_named_layer(
						    root,
						    "mak4.popup.backdrop") ||
					    view_has_named_layer(
						    root, "mak4.popup.fill"))
						ctx->menu_has_owned_layer = 1;
					inspect_glass_views(root,
					                    ctx->glass_cls,
					                    ctx->glass_eff_iv,
					                    &ctx->glass_count,
					                    &ctx->eff_seen,
					                    &ctx->eff_intact);
				}
			}
			ctx->saw_menu_popup = 1;
		}
	}
	if (ctx->saw_menu_popup ||
	    CFAbsoluteTimeGetCurrent() - ctx->started > 1.5) {
		MSG(void, ctx->menu, "cancelTrackingWithoutAnimation");
		CFRunLoopTimerInvalidate(timer);
	}
	objc_autoreleasePoolPop(pool);
}

int
main(void)
{
	void *pool;
	CGColorRef panel, next;
	id app, popup, normal, pv, nv, bd, fill;
	id menu, screen;
	CGPoint loc;
	struct menu_watch ctx;
	CFRunLoopTimerContext tctx;
	CFRunLoopTimerRef timer;

	pool = objc_autoreleasePoolPush();
	panel = CGColorCreateSRGB(.25, .5, .75, 1);
	next = CGColorCreateSRGB(.1, .2, .3, 1);

	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, 1L);

	popup = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	             "initWithContentRect:styleMask:backing:defer:", CGRect,
	             CGRectMake(0, 0, 120, 80), unsigned long, 0UL,
	             unsigned long, 2UL, BOOL, NO);
	MSG1(void, popup, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, popup, "setLevel:", long, 25L);
	pv = MSG1(id, MSG(id, CLS("NSVisualEffectView"), "alloc"),
	          "initWithFrame:", CGRect, CGRectMake(0, 0, 120, 80));
	MSG1(void, pv, "setBlendingMode:", long, 0L);
	MSG1(void, pv, "setState:", long, 1L);
	MSG1(void, popup, "setContentView:", id, pv);
	MSG(void, popup, "displayIfNeeded");

	normal = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              CGRectMake(0, 0, 120, 80), unsigned long, 1UL,
	              unsigned long, 2UL, BOOL, NO);
	MSG1(void, normal, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, normal, "setLevel:", long, 0L);
	nv = MSG1(id, MSG(id, CLS("NSVisualEffectView"), "alloc"),
	          "initWithFrame:", CGRect, CGRectMake(0, 0, 120, 80));
	MSG1(void, nv, "setBlendingMode:", long, 0L);
	MSG1(void, nv, "setState:", long, 1L);
	MSG1(void, normal, "setContentView:", id, nv);
	MSG(void, normal, "displayIfNeeded");

	mak4_popup_material_install(.25, .5, .75, .7);
	MSG(void, pv, "updateLayer");
	MSG(void, nv, "updateLayer");
	bd = find_named(MSG(id, pv, "layer"), "mak4.popup.backdrop");
	fill = find_named(MSG(id, pv, "layer"), "mak4.popup.fill");
	check(bd && mak4_kind(bd, "CABackdropLayer"),
	      "popup window gets owned CABackdropLayer");
	check(fill &&
	              CGColorEqualToColor(
			      MSG(CGColorRef, fill, "backgroundColor"),
			      panel) &&
	              fabsf(MSG(float, fill, "opacity") - .7f) < 1e-6f,
	      "popup window gets owned tinted fill CALayer");
	check(count_chameleon(MSG(id, pv, "layer")) == 0,
	      "popup layer tree introduces no CAChameleonLayer");
	check(!find_named(MSG(id, nv, "layer"), "mak4.popup.backdrop") &&
	              !find_named(MSG(id, nv, "layer"), "mak4.popup.fill"),
	      "normal window visual effect view is untouched");

	mak4_popup_material_install(.1, .2, .3, .5);
	check(CGColorEqualToColor(MSG(CGColorRef, fill, "backgroundColor"),
	                          next) &&
	              fabsf(MSG(float, fill, "opacity") - .5f) < 1e-6f,
	      "re-install updates existing popup fill color and opacity");

	menu = MSG1(id, MSG(id, CLS("NSMenu"), "alloc"), "initWithTitle:", id,
	            STR("Test"));
	MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	     STR("First"), SEL, (SEL)0, id, STR(""));
	MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	     STR("Second"), SEL, (SEL)0, id, STR(""));
	screen = MSG(id, CLS("NSScreen"), "mainScreen");
	if (!screen)
		screen = MSG(id, MSG(id, CLS("NSScreen"), "screens"),
		             "firstObject");
	if (screen) {
		CGRect sf = MSG(CGRect, screen, "frame");

		loc = CGPointMake(CGRectGetMidX(sf), CGRectGetMidY(sf));
	} else {
		loc = CGPointMake(200, 200);
	}
	memset(&ctx, 0, sizeof(ctx));
	ctx.menu = menu;
	ctx.popup_win_cls = objc_getClass("NSPopupMenuWindow");
	ctx.glass_cls = objc_getClass("NSGlassEffectView");
	ctx.glass_eff_iv =
		ctx.glass_cls ?
			class_getInstanceVariable(ctx.glass_cls,
			                          "_effectsViewIfExists") :
			NULL;
	ctx.started = CFAbsoluteTimeGetCurrent();
	ctx.eff_intact = 1;
	memset(&tctx, 0, sizeof(tctx));
	tctx.info = &ctx;
	timer = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + 0.02,
	                             0.02, 0, 0, on_menu_timer, &tctx);
	CFRunLoopAddTimer(CFRunLoopGetMain(), timer, kCFRunLoopCommonModes);
	MSG3(BOOL, menu, "popUpMenuPositioningItem:atLocation:inView:", id,
	     nil, CGPoint, loc, id, nil);
	CFRunLoopTimerInvalidate(timer);
	CFRelease(timer);
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
	check(ctx.saw_menu_popup,
	      "real NSMenu popup opens a visible NSPopupMenuWindow");
	check(!ctx.menu_has_owned_layer,
	      "NSPopupMenuWindow and proxied glass window have no owned popup "
	      "material layers");
	check(ctx.glass_count > 0 && ctx.eff_seen > 0 && ctx.eff_intact,
	      "NSMenu popup NSGlassEffectView keeps _effectsViewIfExists "
	      "superview intact");
	MSG(void, menu, "release");

	mak4_popup_material_remove();
	check(!find_named(MSG(id, pv, "layer"), "mak4.popup.backdrop") &&
	              !find_named(MSG(id, pv, "layer"), "mak4.popup.fill"),
	      "remove strips owned popup backdrop and fill layers");
	check(mak4_popup_material_clear() == 1,
	      "clear reports no remaining hooks or tracked popup state");
	MSG(void, popup, "close");
	MSG(void, normal, "close");
	MSG(void, pv, "release");
	MSG(void, nv, "release");
	MSG(void, popup, "release");
	MSG(void, normal, "release");
	CGColorRelease(panel);
	CGColorRelease(next);
	objc_autoreleasePoolPop(pool);
	return failed;
}
