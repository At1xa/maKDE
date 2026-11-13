#import <AppKit/AppKit.h>
#include <math.h>
#include <objc/runtime.h>
#include <stdio.h>

#include "../src/buttons/contract.h"
#include "../src/buttons/metrics.h"

#define CHECK(x) do { if (!(x)) { \
	fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
	return 1; } } while (0)

static void
fixture(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
}

int
main(void)
{
	@autoreleasepool {
		Class cls;
		SEL selector;
		Method method;
		const char *invalid[] = {
		    "@56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16@48",
		    "v56@0:8{CGRect={CGPoint=ff}{CGSize=ff}}16@48",
		    "v56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16^v48",
		    "v16@0:8"
		};
		struct mak4_buttons_vp_contract vp;
		unsigned i;

		[NSApplication sharedApplication];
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
		CHECK(fabs(mak4_button_contents_scale(44.0, 14.0, 14.0, 2.0) - 2.0) < 1e-6);
		CHECK(fabs(mak4_button_contents_scale(22.0, 14.0, 14.0, 1.0) - 1.0) < 1e-6);
		CHECK(fabs(mak4_button_contents_scale(40.0, 14.0, 14.0, 2.0) - (40.0 / 22.0)) < 1e-6);
		cls = objc_allocateClassPair([NSObject class], "MAK4ButtonContractFixture", 0);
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
		CHECK(mak4_buttons_update_matches(class_getInstanceMethod(cls, selector)));
		for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
			char name[32];
			snprintf(name, sizeof(name), "invalid%u", i);
			selector = sel_registerName(name);
			CHECK(class_addMethod(cls, selector, (IMP)fixture, invalid[i]));
			CHECK(!mak4_buttons_update_matches(class_getInstanceMethod(cls, selector)));
		}
		puts("PASS: AppKit button ABI matches; incompatible contracts rejected");
	}
	return 0;
}
