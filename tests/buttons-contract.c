#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <copyfile.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "helpers.h"

#include "../src/buttons/contract.h"
#include "../src/buttons/metrics.h"
#include "../src/objc.h"

typedef const char *(*btn_call_fn)(const char *, const char *);

static void
draw_view(id view)
{
	CGRect b = MSG(CGRect, view, "bounds");
	id rep = MSG1(id, view,
	              "bitmapImageRepForCachingDisplayInRect:", CGRect, b);

	CHECK(rep);
	MSG2(void, view, "cacheDisplayInRect:toBitmapImageRep:", CGRect, b, id,
	     rep);
}

static void
check_button_contents(id *btns)
{
	unsigned i;

	for (i = 0; i < 3; i++) {
		id lay, cnt;

		draw_view(btns[i]);
		lay = MSG(id, btns[i], "layer");
		cnt = lay ? MSG(id, lay, "contents") : nil;
		CHECK(lay && cnt &&
		      CFGetTypeID((CFTypeRef)cnt) == CGImageGetTypeID() &&
		      !MSG(BOOL, btns[i], "isHidden"));
	}
}

static void
check_hidden_titlebar_cycle(void)
{
	char dir[PATH_MAX], path[PATH_MAX];
	void *dl;
	btn_call_fn call;
	id app, win, btns[3], cont, cur;
	unsigned i;

	if (access("build/window-buttons.dylib", R_OK) ||
	    access("build/assets/buttons/close_active@2x.png", R_OK))
		return;
	test_mkdtemp(dir, sizeof(dir), "mak4-btn-contract");
	CHECK(snprintf(path, sizeof(path),
	               "%s/window-buttons-contract-%d.dylib", dir,
	               (int)getpid()) < (int)sizeof(path));
	CHECK(copyfile("build/window-buttons.dylib", path, NULL,
	               COPYFILE_ALL) == 0);
	dl = dlopen(path, RTLD_LOCAL | RTLD_NOW);
	CHECK(dl);
	call = (btn_call_fn)dlsym(dl, "mak4_buttons_call");
	CHECK(call &&
	      !strncmp(call("set", "build/assets/buttons"), "PASS", 4));

	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, 2L);
	win = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	           "initWithContentRect:styleMask:backing:defer:", CGRect,
	           CGRectMake(0.0, 0.0, 320.0, 200.0), unsigned long,
	           1UL | 2UL | 4UL | 8UL | (1UL << 15), unsigned long, 2UL,
	           BOOL, NO);
	CHECK(win);
	MSG1(void, win, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, win, "setTitlebarAppearsTransparent:", BOOL, YES);
	for (i = 0; i < 3; i++) {
		btns[i] = MSG1(id, win, "standardWindowButton:", unsigned long,
		               (unsigned long)i);
		CHECK(btns[i]);
	}
	check_button_contents(btns);

	cont = nil;
	for (cur = MSG(id, btns[0], "superview"); cur;
	     cur = MSG(id, cur, "superview")) {
		if (!strcmp(class_getName(object_getClass(cur)),
		            "NSTitlebarContainerView")) {
			cont = cur;
			break;
		}
	}
	CHECK(cont);
	/* Mirror Electron WindowButtonsProxy setVisible:NO -> YES across
	 * miniaturize / deminiaturize. */
	MSG1(void, cont, "setHidden:", BOOL, YES);
	MSG1(void, cont, "setHidden:", BOOL, NO);
	for (i = 0; i < 3; i++)
		MSG1(void, btns[i], "setNeedsDisplay:", BOOL, YES);
	check_button_contents(btns);

	CHECK(!strncmp(call("restore", ""), "PASS", 4));
	MSG(void, win, "close");
	MSG(void, win, "release");
	CHECK(dlclose(dl) == 0);
	test_rmtree(dir);
}

static void
fixture(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
}

int
main(void)
{
	static const char *const invalid[] = {
		"@56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16@48",
		"v56@0:8{CGRect={CGPoint=ff}{CGSize=ff}}16@48",
		"v56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16^v48", "v16@0:8"
	};
	void *pool;
	Class cls;
	SEL selector;
	Method method;
	struct mak4_buttons_vp_contract vp;
	unsigned i;

	pool = objc_autoreleasePoolPush();
	MSG(id, CLS("NSApplication"), "sharedApplication");
	CHECK(mak4_buttons_update_method());
	CHECK(!mak4_buttons_update_matches(NULL));
	CHECK(!mak4_buttons_vp_contract(NULL));
	CHECK(!mak4_buttons_vp_named_contract("NoSuchButtonProvider", &vp));
	CHECK(mak4_buttons_vp_named_contract(
		"NSThemeWidgetAppearanceBasedVisualProvider", &vp));
	if (objc_getClass("NSThemeWidgetAquaduckVisualProvider")) {
		CHECK(mak4_buttons_vp_contract(&vp));
		CHECK(vp.layout && vp.layout_anim && vp.update_layer &&
		      vp.update_subviews && vp.update_subviews_anim &&
		      vp.remove_subviews && vp.has_subviews && vp.button_cell);
	}
	CHECK(fabs(mak4_button_contents_scale(44.0, 14.0, 14.0, 2.0) - 2.0) <
	      1e-6);
	CHECK(fabs(mak4_button_contents_scale(22.0, 14.0, 14.0, 1.0) - 1.0) <
	      1e-6);
	CHECK(fabs(mak4_button_contents_scale(40.0, 14.0, 14.0, 2.0) -
	           (40.0 / 22.0)) < 1e-6);
	cls = objc_allocateClassPair(objc_getClass("NSObject"),
	                             "MAK4ButtonContractFixture", 0);
	CHECK(cls);
	selector = sel_registerName("updateLayerWithFrame:inView:");
	CHECK(class_addMethod(cls, selector, (IMP)fixture,
	                      "v56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16@48"));
	objc_registerClassPair(cls);
	method = class_getInstanceMethod(cls, selector);
	CHECK(mak4_buttons_update_matches(method));
	selector = sel_registerName("withoutOffsets:inView:");
	CHECK(class_addMethod(cls, selector, (IMP)fixture,
	                      "v@:{CGRect={CGPoint=dd}{CGSize=dd}}@"));
	CHECK(mak4_buttons_update_matches(
		class_getInstanceMethod(cls, selector)));
	for (i = 0; i < TEST_LEN(invalid); i++) {
		char name[32];

		snprintf(name, sizeof(name), "invalid%u", i);
		selector = sel_registerName(name);
		CHECK(class_addMethod(cls, selector, (IMP)fixture,
		                      invalid[i]));
		CHECK(!mak4_buttons_update_matches(
			class_getInstanceMethod(cls, selector)));
	}
	check_hidden_titlebar_cycle();
	puts("PASS: AppKit button ABI matches; incompatible contracts "
	     "rejected");
	objc_autoreleasePoolPop(pool);
	return 0;
}
