#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/menubar/status-pixels.h"

extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *pool);

static unsigned presses;
static CGPoint pressed;
static CGPoint windowpoint;

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, \
                    #e); \
                exit(1); \
        } \
} while (0)

static id
object(id value, const char *name)
{
	return ((id (*)(id, SEL))objc_msgSend)(value, sel_registerName(name));
}

static long
number(id value, const char *name)
{
	return ((long (*)(id, SEL))objc_msgSend)(value,
	    sel_registerName(name));
}

static void
down(id self, SEL selector, id event)
{
	CGPoint point;

	(void)selector;
	CHECK(object(self, "window"));
	point = ((CGPoint (*)(id, SEL))objc_msgSend)(event,
	    sel_registerName("locationInWindow"));
	windowpoint = point;
	pressed = ((CGPoint (*)(id, SEL, CGPoint, id))objc_msgSend)(self,
	    sel_registerName("convertPoint:fromView:"), point, nil);
	presses++;
}

static unsigned
sources(void)
{
	CFArrayRef windows;
	CFDictionaryRef window;
	CFIndex i;
	int owner, level;
	unsigned count = 0;

	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	    kCGNullWindowID);
	CHECK(windows);
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		window = CFArrayGetValueAtIndex(windows, i);
		CHECK(CFNumberGetValue(CFDictionaryGetValue(window,
		    kCGWindowOwnerPID), kCFNumberIntType, &owner));
		CHECK(CFNumberGetValue(CFDictionaryGetValue(window,
		    kCGWindowLayer), kCFNumberIntType, &level));
		count += owner == getpid() && level == 25;
	}
	CFRelease(windows);
	return count;
}

int
main(int argc, char **argv)
{
	const char *(*call)(const char *, const char *);
	CFDictionaryRef (*state)(void *);
	int (*terminate)(void *, void *);
	char directory[] = "build/probe/status-window-input.XXXXXX";
	char path[1024], channel[64], service[128], input[128], layout[512];
	void *library, *pool, *creation, *operation;
	id application, bar, item, view, native, parent;
	Class class;
	CFDictionaryRef record;
	IOSurfaceRef surface = NULL;
	mach_port_t receiver;
	uint64_t received;
	int64_t identity;
	pid_t owner;
	FILE *file;
	unsigned i;

	CHECK(argc == 2);
	pool = objc_autoreleasePoolPush();
	snprintf(channel, sizeof(channel), "window-input-%d", getpid());
	setenv("MAK4_PANEL_CHANNEL", channel, 1);
	snprintf(service, sizeof(service), "org.mak4.panel.status-pixels.%s",
	    channel);
	CHECK(mak4_status_pixels_listen(service, &receiver) == KERN_SUCCESS);
	application = object((id)objc_getClass("NSApplication"),
	    "sharedApplication");
	((void (*)(id, SEL, long))objc_msgSend)(application,
	    sel_registerName("setActivationPolicy:"), 2);
	library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
	CHECK(library);
	call = dlsym(library, "mak4_menubar_status_call");
	state = dlsym(library, "mak4_status_lifecycle_state");
	terminate = dlsym(library, "mak4_status_window_term");
	CHECK(call && state && terminate);
	class = objc_allocateClassPair(objc_getClass("NSView"),
	    "FixtureNSHostingView", 0);
	CHECK(class && class_addMethod(class, sel_registerName("mouseDown:"),
	    (IMP)down, "v24@0:8@16"));
	objc_registerClassPair(class);
	creation = objc_autoreleasePoolPush();
	bar = object((id)objc_getClass("NSStatusBar"), "systemStatusBar");
	item = ((id (*)(id, SEL, double))objc_msgSend)(bar,
	    sel_registerName("statusItemWithLength:"), 22);
	object(item, "retain");
	view = ((id (*)(id, SEL, CGRect))objc_msgSend)(
	    object((id)class, "alloc"), sel_registerName("initWithFrame:"),
	    CGRectMake(0, 0, 22, 22));
	((void (*)(id, SEL, id))objc_msgSend)(item,
	    sel_registerName("setView:"), view);
	native = object(object(view, "window"), "retain");
	parent = object(object(view, "superview"), "retain");
	objc_autoreleasePoolPop(creation);
	mkdir("build/probe", 0755);
	CHECK(native && parent && mkdtemp(directory));
	/* A logical item may own a model without a native source window. */
	operation = objc_autoreleasePoolPush();
	{
		Class local = objc_getClass("NSLocalStatusItem");
		Class scene = objc_getClass("NSSceneStatusItem");

		if (local && ((signed char (*)(id, SEL, Class))objc_msgSend)(item,
		    sel_registerName("isKindOfClass:"), local)) {
			((void (*)(id, SEL, signed char))objc_msgSend)(
			    object_getIvar(item,
			    class_getInstanceVariable(local, "_cgsItem")),
			    sel_registerName("setInstalled:"), 0);
		} else if (scene &&
		    ((signed char (*)(id, SEL, Class))objc_msgSend)(item,
		    sel_registerName("isKindOfClass:"), scene)) {
			Ivar sid = class_getInstanceVariable(scene,
			    "_sceneIdentifier");
			Ivar inv = class_getInstanceVariable(scene, "_invalid");

			((void (*)(id, SEL))objc_msgSend)(item,
			    sel_registerName("_uninstall"));
			if (sid)
				object_setIvarWithStrongDefault(item, sid, nil);
			if (inv)
				*((signed char *)((char *)item +
				    ivar_getOffset(inv))) = 0;
		}
	}
	((void (*)(id, SEL, id))objc_msgSend)(native,
	    sel_registerName("orderOut:"), nil);
	CHECK(terminate(item, native));
	CHECK(number(native, "windowNumber") == -1);
	CHECK(object(item, "_window") == native);
	objc_autoreleasePoolPop(operation);
	snprintf(path, sizeof(path), "%s/bar.json", directory);
	CHECK((file = fopen(path, "w")));
	fputs("{\"integrated\":true,\"customViews\":true,"
	    "\"location\":\"top\",\"thickness\":48}", file);
	CHECK(!fclose(file));
	operation = objc_autoreleasePoolPush();
	CHECK(!strncmp(call("set", directory), "PASS:", 5));
	objc_autoreleasePoolPop(operation);
	record = state(item);
	CHECK(record && CFNumberGetValue(CFDictionaryGetValue(record,
	    CFSTR("identity")), kCFNumberSInt64Type, &identity));
	CHECK(identity > UINT32_MAX);
	snprintf(layout, sizeof(layout), "%d 1000 800 48 1", getpid());
	call("remote-status-layout", layout);
	snprintf(layout, sizeof(layout), "[{\"window\":%lld,\"visible\":true,"
	    "\"frame\":\"{{1000, 800}, {30.5, 48.5}}\","
	    "\"cell\":\"{30.5, 48.5}\",\"scale\":1}]",
	    (long long)identity);
	call("remote-layout", layout);
	for (i = 0; i < 300 && !surface; i++) {
		operation = objc_autoreleasePoolPush();
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
		mak4_status_receive_pixels(receiver, 0, &owner, &received,
		    &surface, NULL);
		objc_autoreleasePoolPop(operation);
	}
	CHECK(surface && owner == getpid() && received == (uint64_t)identity);
	CFRelease(surface);
	CHECK(object(view, "window") == native);
	CHECK(number(native, "windowNumber") == -1);
	CHECK(!sources());
	snprintf(input, sizeof(input), "%lld 1 15 24 1 0",
	    (long long)identity);
	CHECK(!strncmp(call("remote-input", input), "PASS:", 5));
	CHECK(presses == 1 &&
	    CGPointEqualToPoint(pressed, CGPointMake(11, 11)));
	CHECK(CGPointEqualToPoint(windowpoint, CGPointMake(15, 24)));
	CHECK(!sources());
	snprintf(layout, sizeof(layout),
	    "[{\"window\":%lld,\"visible\":false}]", (long long)identity);
	call("remote-layout", layout);
	CHECK(!((signed char (*)(id, SEL))objc_msgSend)(native,
	    sel_registerName("isVisible")));
	call("remote-input", input);
	CHECK(presses == 1);
	snprintf(layout, sizeof(layout), "[{\"window\":%lld,\"visible\":true,"
	    "\"frame\":\"{{1000, 800}, {30.5, 48.5}}\"}]",
	    (long long)identity);
	call("remote-layout", layout);
	CHECK(((signed char (*)(id, SEL))objc_msgSend)(native,
	    sel_registerName("isVisible")));
	call("remote-input", input);
	CHECK(presses == 2 && !sources());
	CHECK(!strncmp(call("restore", ""), "PASS:", 5));
	CHECK(object(view, "window") == native &&
	    object(view, "superview") == parent &&
	    number(native, "windowNumber") > 0);
	((void (*)(id, SEL, id))objc_msgSend)(bar,
	    sel_registerName("removeStatusItem:"), item);
	object(parent, "release");
	object(native, "release");
	object(view, "release");
	object(item, "release");
	CHECK(mach_port_mod_refs(mach_task_self(), receiver,
	    MACH_PORT_RIGHT_RECEIVE, -1) == KERN_SUCCESS);
	unlink(path);
	rmdir(directory);
	objc_autoreleasePoolPop(pool);
	puts("PASS: unbacked view context receives centred forwarded clicks");
	return 0;
}
