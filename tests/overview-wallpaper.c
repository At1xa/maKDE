#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../src/dock/fade-channel.h"
#include "../src/overview/overview-wallpaper.c"

static unsigned previous_retired;
static void previous_retire(void) { previous_retired++; }

static void
check_props_equal(id wallpaper, id filters, id layers)
{
	CHECK(MSG1(BOOL, MSG(id, wallpaper, "filters"), "isEqual:", id, filters));
	CHECK(MSG1(BOOL, MSG(id, wallpaper, "sublayers"), "isEqual:", id, layers));
}

int
main(void)
{
	void *pool;
	id wallpaper, native, filters, child, layers;
	char isolated[PATH_MAX], path[PATH_MAX];
	const char *reply;

	test_mkdtemp(isolated, sizeof(isolated), "mak4-overview-fade");
	CHECK(!setenv("MAK4_PANEL_FADE_DIR", isolated, 1));
	pool = objc_autoreleasePoolPush();
	wallpaper = MSG(id, CLS("CALayerHost"), "layer");
	MSG1(void, wallpaper, "setName:", id, STR("com.apple.wallpaper"));
	native = MSG1(id, CLS("CAFilter"), "filterWithType:", id, STR("gaussianBlur"));
	filters = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, native);
	MSG1(void, wallpaper, "setFilters:", id, filters);
	child = MSG(id, CLS("CALayer"), "layer");
	MSG1(void, wallpaper, "addSublayer:", id, child);
	layers = MSG(id, wallpaper, "sublayers");
	CHECK(!strcmp(mak4_overview_call("status", ""), "HALT: Overview fade inactive.\n"));
	objc_setAssociatedObject(CLS("CAContext"), registry_key(),
	    MSG1(id, CLS("NSValue"), "valueWithPointer:", void *, previous_retire),
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	activate();
	CHECK(previous_retired == 1 && !retired && objc_getAssociatedObject(CLS("CAContext"), registry_key()));
	check_props_equal(wallpaper, filters, layers);
	CHECK(!strcmp(mak4_overview_call("status", ""), "PASS: Overview fade active.\n"));
	retire();
	CHECK(retired && !objc_getAssociatedObject(CLS("CAContext"), registry_key()));
	check_props_equal(wallpaper, filters, layers);
	CHECK(!strcmp(mak4_overview_call("status", ""), "HALT: Overview fade inactive.\n"));

	activate();
	CHECK(!retired && owner_is_ours() && !strcmp(mak4_overview_call("status", ""), "PASS: Overview fade active.\n"));
	CHECK(!strncmp(mak4_overview_call("bogus", ""), "ERROR:", 6) &&
	    !strncmp(mak4_overview_call(NULL, ""), "ERROR:", 6));
	CHECK(!strcmp(mak4_overview_call("restore", ""), "PASS: Overview fade restored.\n"));
	CHECK(retired && !objc_getAssociatedObject(CLS("CAContext"), registry_key()));
	check_props_equal(wallpaper, filters, layers);
	CHECK(!strcmp(mak4_overview_call("status", ""), "HALT: Overview fade inactive.\n") &&
	    !strcmp(mak4_overview_call("restore", ""), "PASS: Overview fade restored.\n"));

	activate();
	CHECK(!retired && owner_is_ours());
	objc_setAssociatedObject(CLS("CAContext"), registry_key(),
	    MSG1(id, CLS("NSValue"), "valueWithPointer:", void *, previous_retire),
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	CHECK(!strncmp(mak4_overview_call("status", ""), "ERROR:", 6));
	reply = mak4_overview_call("restore", "");
	CHECK(!strcmp(reply, "PASS: Overview fade restored.\n") &&
	    retired && objc_getAssociatedObject(CLS("CAContext"), registry_key()));
	objc_setAssociatedObject(CLS("CAContext"), registry_key(), nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);

	CHECK(mak4_fade_channel_path(path, sizeof(path), "panel-fade.status"));
	test_rmtree(isolated);
	objc_autoreleasePoolPop(pool);
	puts("PASS: fade runtime retires previous owner, answers status/restore, "
	    "and leaves native wallpaper filters and sublayers untouched");
	return 0;
}
