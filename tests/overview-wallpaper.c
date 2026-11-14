#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <signal.h>
#include <stdio.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../src/dock/fade-channel.h"

static uid_t
fixture_uid(void)
{
	return 1000000 + (uid_t)getpid();
}

#define getuid fixture_uid
#define token publisher_token
#include "../src/dock/overview-notice.c"
#undef token
#undef getuid
#include "../src/dock/overview-blur.c"
#include "../src/dock/overview-wallpaper.c"

static id fixture_root, fixtures;

#define CHECK(e) do { if (!(e)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
    exit(1); \
} } while (0)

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
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.1, 0);
}

int
main(void)
{
	void *pool;
	id wallpaper, native, saved, context;
	Class fixture;
	Method method;
	IMP original;
	pid_t child;
	char name[128], isolated[] = "/private/tmp/mak4-overview-fade-XXXXXX";
	char status_path[PATH_MAX];
	int status;

	CHECK(mkdtemp(isolated));
	CHECK(!setenv("MAK4_PANEL_FADE_DIR", isolated, 1));
	pool = objc_autoreleasePoolPush();
	wallpaper = MSG(id, CLS("CALayerHost"), "layer");
	MSG1(void, wallpaper, "setName:", id, STR("com.apple.wallpaper"));
	native = MSG1(id, CLS("CAFilter"), "filterWithType:", id,
	    STR("gaussianBlur"));
	saved = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, native);
	MSG1(void, wallpaper, "setFilters:", id, saved);
	fixture_root = wallpaper;
	fixture = objc_allocateClassPair(objc_getClass("NSObject"),
	    "Mak4WallpaperContextFixture", 0);
	CHECK(fixture != Nil);
	CHECK(class_addMethod(fixture, sel_registerName("layer"),
	    (IMP)context_layer, "@16@0:8"));
	objc_registerClassPair(fixture);
	context = MSG(id, (id)fixture, "new");
	fixtures = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, context);
	method = class_getClassMethod(objc_getClass("CAContext"),
	    sel_registerName("allContexts"));
	CHECK(method);
	original = method_setImplementation(method, (IMP)all_contexts);
	pump();
	CHECK(token >= 0);
	CHECK(!mak4_overview_notice_install(-1, 0, 0));
	CHECK(mak4_overview_notice_install(0.1, 0.2, 0.3));
	CHECK(mak4_overview_notice_hooked());
	pump();
	CHECK(!wallpapers);
	mak4_overview_notice_set_active(1);
	pump();
	CHECK(wallpapers && wallpapers->layer == wallpaper);
	CHECK(MSG(unsigned long, MSG(id, wallpaper, "filters"),
	    "count") == 2);
	CHECK(tint_g == 0.2);
	mak4_overview_notice_set_active(0);
	pump();
	CHECK(!wallpapers);
	CHECK(MSG1(BOOL, MSG(id, wallpaper, "filters"),
	    "isEqual:", id, saved));
	mak4_overview_notice_set_active(1);
	pump();
	CHECK(wallpapers);
	mak4_overview_notice_remove();
	pump();
	CHECK(!wallpapers && !owner);
	CHECK(!mak4_overview_blur_hooked());
	CHECK(!mak4_overview_notice_hooked());

	/* Restore even when the producer dies during overview. */
	child = fork();
	CHECK(child >= 0);
	if (!child) {
		pause();
		_exit(0);
	}
	CHECK(mak4_overview_notice_install(0.1, 0.2, 0.3));
	CHECK(notify_set_state(publisher_token,
	    (uint64_t)(uint32_t)child << 32 |
	    color | MAK4_OVERVIEW_ENABLED | MAK4_OVERVIEW_ACTIVE) == 0);
	mak4_overview_notice_name(name, sizeof(name));
	CHECK(notify_post(name) == 0);
	pump();
	CHECK(wallpapers && dock == child);
	CHECK(kill(child, SIGTERM) == 0);
	CHECK(waitpid(child, &status, 0) == child);
	pump();
	CHECK(!wallpapers && !owner);
	CHECK(!mak4_overview_blur_hooked());
	mak4_overview_notice_remove();
	pump();
	CHECK(mak4_overview_notice_install(0.1, 0.2, 0.3));
	mak4_overview_notice_set_active(1);
	pump();
	CHECK(wallpapers);
	retire();
	pump();
	CHECK(retired && token == -1 && !owner && !wallpapers);
	CHECK(!objc_getAssociatedObject(CLS("CAContext"), registry_key()));
	mak4_overview_notice_remove();
	method_setImplementation(method, original);
	MSG(void, context, "release");
	objc_autoreleasePoolPop(pool);
	CHECK(mak4_fade_channel_path(status_path, sizeof(status_path),
	    "panel-fade.status"));
	CHECK(!unlink(status_path));
	CHECK(!rmdir(isolated));
	puts("PASS: overview transport, filter restore and producer death");
	return 0;
}
