#include <stdio.h>

#include "../src/dock/overview-blur.c"

static id fixtures, fixture_root;
static int failed;

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
        failed = 1; \
    } \
} while (0)

static id
all_contexts(id self, SEL selector)
{
	(void)self;
	(void)selector;
	return fixtures;
}

static id
context_layer(id self, SEL selector)
{
	(void)self;
	(void)selector;
	return fixture_root;
}

static void
pump(void)
{
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, 0);
}

static unsigned long
count(id object, const char *property)
{
	return MSG(unsigned long, MSG(id, object, property), "count");
}

int
main(void)
{
	void *pool;
	id root, wallpaper, other, named, second, native, saved, context;
	Method method;
	IMP original;
	Class fixture;

	pool = objc_autoreleasePoolPush();
	root = MSG(id, CLS("CALayer"), "layer");
	wallpaper = MSG(id, CLS("CALayerHost"), "layer");
	other = MSG(id, CLS("CALayerHost"), "layer");
	named = MSG(id, CLS("CALayer"), "layer");
	second = MSG(id, CLS("CALayerHost"), "layer");
	MSG1(void, wallpaper, "setName:", id, STR("com.apple.wallpaper"));
	MSG1(void, other, "setName:", id, STR("com.apple.content"));
	MSG1(void, named, "setName:", id, STR("com.apple.wallpaper"));
	MSG1(void, second, "setName:", id, STR("com.apple.wallpaper"));
	MSG1(void, wallpaper, "setBounds:", CGRect,
	    ((CGRect){{0, 0}, {320, 240}}));
	MSG1(void, root, "addSublayer:", id, wallpaper);
	MSG1(void, root, "addSublayer:", id, other);
	MSG1(void, root, "addSublayer:", id, named);
	MSG1(void, named, "addSublayer:", id, second);
	native = MSG1(id, CLS("CAFilter"), "filterWithType:", id,
	    STR("gaussianBlur"));
	CHECK(native != nil);
	saved = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, native);
	MSG1(void, wallpaper, "setFilters:", id, saved);

	/* Use real QuartzCore layers, with an isolated list of contexts. */
	fixture = objc_allocateClassPair(objc_getClass("NSObject"),
	    "Mak4OverviewBlurFixture", 0);
	CHECK(fixture != Nil);
	CHECK(class_addMethod(fixture, sel_registerName("layer"),
	    (IMP)context_layer, "@16@0:8"));
	objc_registerClassPair(fixture);
	context = MSG(id, (id)fixture, "new");
	fixture_root = root;
	fixtures = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, context);
	method = class_getClassMethod(objc_getClass("CAContext"),
	    sel_registerName("allContexts"));
	CHECK(method != NULL);
	original = method_setImplementation(method, (IMP)all_contexts);

	CHECK(mak4_overview_blur_install(0.1, 0.2, 0.3));
	CHECK(mak4_overview_blur_hooked());
	mak4_overview_blur_set_active(1);
	pump();
	CHECK(count(wallpaper, "filters") == 2);
	CHECK(count(wallpaper, "sublayers") == 1);
	CHECK(count(second, "filters") == 1);
	CHECK(count(other, "filters") == 0);
	CHECK(count(named, "filters") == 0);
	CHECK(count(root, "filters") == 0);
	mak4_overview_blur_set_active(1);
	pump();
	CHECK(count(wallpaper, "filters") == 2);
	CHECK(count(wallpaper, "sublayers") == 1);
	CHECK(CGRectEqualToRect(MSG(CGRect, wallpapers->tint, "frame"),
	    MSG(CGRect, wallpapers->layer, "bounds")));
	MSG(void, wallpaper, "removeFromSuperlayer");
	fixtures = MSG(id, CLS("NSArray"), "array");
	mak4_overview_blur_set_active(0);
	pump();
	CHECK(mak4_overview_blur_hooked());
	CHECK(MSG1(BOOL, MSG(id, wallpaper, "filters"),
	    "isEqual:", id, saved));
	CHECK(count(wallpaper, "sublayers") == 0);
	CHECK(MSG(id, second, "filters") == nil);
	CHECK(wallpapers == NULL);
	mak4_overview_blur_remove();
	CHECK(!mak4_overview_blur_hooked());

	/* Queued activation must not enter a later install. */
	fixtures = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, context);
	CHECK(mak4_overview_blur_install(0.1, 0.2, 0.3));
	mak4_overview_blur_set_active(1);
	mak4_overview_blur_remove();
	CHECK(mak4_overview_blur_install(0.1, 0.2, 0.3));
	pump();
	CHECK(wallpapers == NULL);
	mak4_overview_blur_remove();
	method_setImplementation(method, original);
	MSG(void, context, "release");
	objc_autoreleasePoolPop(pool);
	if (!failed)
		puts("PASS: wallpaper matching, context loss and reinstall");
	return failed;
}
