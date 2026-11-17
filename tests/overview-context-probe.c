#define MAK4_OVERVIEW_PROBE_TEST
#include "../scripts/overview-context-probe.c"

#define CHECK(e) do { if (!(e)) { \
	fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #e); \
	exit(1); \
} } while (0)

static id fixture_root, fixture_contexts;

static id
contexts(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return fixture_contexts;
}

static id
layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return fixture_root;
}

int
main(void)
{
	void *pool;
	Class fixture;
	Method method;
	IMP original;
	id context, child, filter, filters;
	char path[] = "/private/tmp/mak4-overview-probe-XXXXXX", text[4096];
	FILE *file;
	size_t length;
	int fd;

	pool = objc_autoreleasePoolPush();
	fixture_root = MSG(id, CLS("CALayer"), "layer");
	child = MSG(id, CLS("CALayerHost"), "layer");
	MSG1(void, child, "setName:", id, STR("com.apple.wallpaper"));
	MSG1(void, child, "setOpacity:", float, 0.75f);
	MSG1(void, child, "setFrame:", CGRect, CGRectMake(13, 7, 132, 48));
	filter = MSG1(id, CLS("CAFilter"), "filterWithType:", id,
	    STR("gaussianBlur"));
	filters = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, filter);
	MSG1(void, child, "setFilters:", id, filters);
	MSG1(void, fixture_root, "addSublayer:", id, child);
	fixture = objc_allocateClassPair(objc_getClass("NSObject"),
	    "MAK4OverviewContextReadFixture", 0);
	CHECK(fixture);
	CHECK(class_addMethod(fixture, sel_registerName("layer"),
	    (IMP)layer, "@16@0:8"));
	objc_registerClassPair(fixture);
	context = MSG(id, fixture, "new");
	fixture_contexts = MSG1(id, CLS("NSArray"), "arrayWithObject:",
	    id, context);
	method = class_getClassMethod(objc_getClass("CAContext"),
	    sel_registerName("allContexts"));
	CHECK(method);
	original = method_setImplementation(method, (IMP)contexts);
	fd = mkstemp(path);
	CHECK(fd >= 0 && !close(fd) && !unlink(path));
	CHECK(!setenv("MAK4_OVERVIEW_PROBE_FILE", path, 1));
	start();
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.1, 0);
	CHECK(MSG(float, child, "opacity") == 0.75f);
	CHECK(MSG(id, child, "superlayer") == fixture_root);
	CHECK(MSG(id, child, "filters") == filters);
	file = fopen(path, "r");
	CHECK(file);
	length = fread(text, 1, sizeof(text) - 1, file);
	text[length] = '\0';
	fclose(file);
	CHECK(strstr(text, "snapshot=0"));
	CHECK(strstr(text, "com.apple.wallpaper"));
	CHECK(strstr(text, "opacity=0.750"));
	CHECK(strstr(text, "frame=13.00,7.00,132.00,48.00"));
	CHECK(strstr(text, "backgroundFilters="));
	CHECK(strstr(text, "gaussianBlur"));
	CHECK(!unlink(path));
	method_setImplementation(method, original);
	MSG(void, context, "release");
	objc_autoreleasePoolPop(pool);
	puts("PASS: context probe records layers without changing them");
	return 0;
}
