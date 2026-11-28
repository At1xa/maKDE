#define MAK4_OVERVIEW_PROBE_TEST
#include "helpers.h"
#include "../scripts/overview-context-probe.c"

static id fixture_root, fixture_contexts;
static id contexts(id self, SEL cmd) { (void)self; (void)cmd; return fixture_contexts; }
static id layer(id self, SEL cmd) { (void)self; (void)cmd; return fixture_root; }

int main(void) {
	void *pool = objc_autoreleasePoolPush();
	Class fixture = objc_allocateClassPair(objc_getClass("NSObject"), "MAK4OverviewContextReadFixture", 0);
	Method method = class_getClassMethod(objc_getClass("CAContext"), sel_registerName("allContexts"));
	IMP original;
	id context, child, filter, filters;
	char path[] = "/private/tmp/mak4-overview-probe-XXXXXX", text[4096];
	int fd;

	fixture_root = MSG(id, CLS("CALayer"), "layer");
	child = MSG(id, CLS("CALayerHost"), "layer");
	MSG1(void, child, "setName:", id, STR("com.apple.wallpaper"));
	MSG1(void, child, "setOpacity:", float, 0.75f);
	MSG1(void, child, "setFrame:", CGRect, CGRectMake(13, 7, 132, 48));
	filter = MSG1(id, CLS("CAFilter"), "filterWithType:", id, STR("gaussianBlur"));
	filters = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, filter);
	MSG1(void, child, "setFilters:", id, filters);
	MSG1(void, fixture_root, "addSublayer:", id, child);
	CHECK(fixture && class_addMethod(fixture, sel_registerName("layer"), (IMP)layer, "@16@0:8") && method);
	objc_registerClassPair(fixture);
	context = MSG(id, fixture, "new");
	fixture_contexts = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, context);
	original = method_setImplementation(method, (IMP)contexts);
	fd = mkstemp(path);
	CHECK(fd >= 0 && !close(fd) && !unlink(path) && !setenv("MAK4_OVERVIEW_PROBE_FILE", path, 1));
	start();
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.1, 0);
	CHECK(MSG(float, child, "opacity") == 0.75f && MSG(id, child, "superlayer") == fixture_root && MSG(id, child, "filters") == filters);
	test_read_buf(path, text, sizeof(text));
	CHECK(strstr(text, "snapshot=0") && strstr(text, "com.apple.wallpaper") && strstr(text, "opacity=0.750") &&
	    strstr(text, "frame=13.00,7.00,132.00,48.00") && strstr(text, "backgroundFilters=") && strstr(text, "gaussianBlur"));
	CHECK(!unlink(path));
	method_setImplementation(method, original);
	MSG(void, context, "release");
	objc_autoreleasePoolPop(pool);
	puts("PASS: context probe records layers without changing them");
	return 0;
}
