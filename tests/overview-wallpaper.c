#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <unistd.h>

#include "../src/dock/fade-channel.h"
#include "../src/overview/overview-wallpaper.c"

#define CHECK(e) do { if (!(e)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
    exit(1); \
} } while (0)

static unsigned previous_retired;

static void
previous_retire(void)
{
	previous_retired++;
}

int
main(void)
{
	void *pool;
	id wallpaper, native, filters, child, layers;
	char isolated[] = "/private/tmp/mak4-overview-fade-XXXXXX";
	char path[PATH_MAX];

	CHECK(mkdtemp(isolated));
	CHECK(!setenv("MAK4_PANEL_FADE_DIR", isolated, 1));
	pool = objc_autoreleasePoolPush();
	wallpaper = MSG(id, CLS("CALayerHost"), "layer");
	MSG1(void, wallpaper, "setName:", id, STR("com.apple.wallpaper"));
	native = MSG1(id, CLS("CAFilter"), "filterWithType:", id,
	    STR("gaussianBlur"));
	filters = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, native);
	MSG1(void, wallpaper, "setFilters:", id, filters);
	child = MSG(id, CLS("CALayer"), "layer");
	MSG1(void, wallpaper, "addSublayer:", id, child);
	layers = MSG(id, wallpaper, "sublayers");
	objc_setAssociatedObject(CLS("CAContext"), registry_key(),
	    MSG1(id, CLS("NSValue"), "valueWithPointer:", void *,
	    previous_retire), OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	activate();
	CHECK(previous_retired == 1 && !retired);
	CHECK(objc_getAssociatedObject(CLS("CAContext"), registry_key()));
	CHECK(MSG1(BOOL, MSG(id, wallpaper, "filters"), "isEqual:",
	    id, filters));
	CHECK(MSG1(BOOL, MSG(id, wallpaper, "sublayers"), "isEqual:",
	    id, layers));
	retire();
	CHECK(retired);
	CHECK(!objc_getAssociatedObject(CLS("CAContext"), registry_key()));
	CHECK(MSG1(BOOL, MSG(id, wallpaper, "filters"), "isEqual:",
	    id, filters));
	CHECK(MSG1(BOOL, MSG(id, wallpaper, "sublayers"), "isEqual:",
	    id, layers));
	CHECK(mak4_fade_channel_path(path, sizeof(path), "panel-fade.status"));
	CHECK(!unlink(path));
	CHECK(!rmdir(isolated));
	objc_autoreleasePoolPop(pool);
	puts("PASS: fade runtime retires previous owner and leaves native "
	    "wallpaper filters and sublayers untouched");
	return 0;
}
