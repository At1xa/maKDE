#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../src/objc-hook.h"
#include "helpers.h"

static AXError test_observer_create(pid_t, AXObserverCallback,
                                    AXObserverRef *);
static AXUIElementRef test_app_create(pid_t);
static AXError test_set_timeout(AXUIElementRef, float);
static CFRunLoopSourceRef test_observer_source(AXObserverRef);
static AXError test_add_notification(AXObserverRef, AXUIElementRef,
                                     CFStringRef, void *);
static AXError test_copy_attr(AXUIElementRef, CFStringRef, CFTypeRef *);
static CFTypeRef test_cf_retain(CFTypeRef);
static void test_cf_release(CFTypeRef);
static Class test_get_class(const char *);

static Class fake_app_cls;
static pid_t fake_dock_pid;
static CFRunLoopSourceRef fake_source;
static AXObserverCallback last_callback;
static int live_observers, live_apps;
static unsigned add_calls, fail_add_at, already_at;
static int probe_blocks, probe_result;
static dispatch_semaphore_t probe_entered, probe_proceed;

static pid_t
fake_process_id(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return fake_dock_pid;
}

static Class
test_get_class(const char *name)
{
	if (name && !strcmp(name, "NSRunningApplication"))
		return fake_app_cls;
	return objc_getClass(name);
}

static CFTypeRef
test_cf_retain(CFTypeRef obj)
{
	if (obj && CFGetTypeID(obj) == CFNumberGetTypeID())
		__atomic_add_fetch(&live_apps, 1, __ATOMIC_RELAXED);
	return obj ? CFRetain(obj) : NULL;
}

static void
test_cf_release(CFTypeRef obj)
{
	if (!obj)
		return;
	if (CFGetTypeID(obj) == CFStringGetTypeID() &&
	    CFStringHasPrefix((CFStringRef)obj, CFSTR("mkd.test.observer.")))
		__atomic_sub_fetch(&live_observers, 1, __ATOMIC_RELEASE);
	else if (CFGetTypeID(obj) == CFNumberGetTypeID())
		__atomic_sub_fetch(&live_apps, 1, __ATOMIC_RELEASE);
	CFRelease(obj);
}

static AXError
test_observer_create(pid_t pid, AXObserverCallback fn, AXObserverRef *out)
{
	__atomic_add_fetch(&live_observers, 1, __ATOMIC_RELAXED);
	last_callback = fn;
	*out = (AXObserverRef)CFStringCreateWithFormat(
		NULL, NULL, CFSTR("mkd.test.observer.%d"), pid);
	return kAXErrorSuccess;
}

static AXUIElementRef
test_app_create(pid_t pid)
{
	__atomic_add_fetch(&live_apps, 1, __ATOMIC_RELAXED);
	return (AXUIElementRef)CFNumberCreate(NULL, kCFNumberIntType, &pid);
}

static AXError
test_set_timeout(AXUIElementRef app, float timeout)
{
	CHECK(app && timeout == 0.2f);
	return kAXErrorSuccess;
}

static CFRunLoopSourceRef
test_observer_source(AXObserverRef observer)
{
	CHECK(observer);
	return fake_source;
}

static AXError
test_add_notification(AXObserverRef observer, AXUIElementRef app,
                      CFStringRef name, void *context)
{
	unsigned call;

	CHECK(observer && app && name && context);
	call = ++add_calls;
	if (fail_add_at && call == fail_add_at)
		return kAXErrorCannotComplete;
	if (already_at && call == already_at)
		return kAXErrorNotificationAlreadyRegistered;
	return kAXErrorSuccess;
}

static AXError
test_copy_attr(AXUIElementRef el, CFStringRef attr, CFTypeRef *out)
{
	CHECK(el && attr && out);
	if (CFEqual(attr, kAXChildrenAttribute)) {
		const void *kids[1];

		if (probe_blocks) {
			dispatch_semaphore_signal(probe_entered);
			CHECK(!dispatch_semaphore_wait(
				probe_proceed,
				dispatch_time(DISPATCH_TIME_NOW,
				              2 * NSEC_PER_SEC)));
		}
		if (!probe_result) {
			*out = NULL;
			return kAXErrorFailure;
		}
		kids[0] = CFSTR("mkd.test.child");
		*out = CFArrayCreate(NULL, kids, 1, &kCFTypeArrayCallBacks);
		return kAXErrorSuccess;
	}
	if (CFEqual(attr, kAXSubroleAttribute)) {
		*out = CFRetain(CFSTR("AXMissionControlGroup"));
		return kAXErrorSuccess;
	}
	*out = NULL;
	return kAXErrorAttributeUnsupported;
}

#define objc_getClass test_get_class
#define AXObserverCreate test_observer_create
#define AXUIElementCreateApplication test_app_create
#define AXUIElementSetMessagingTimeout test_set_timeout
#define AXObserverGetRunLoopSource test_observer_source
#define AXObserverAddNotification test_add_notification
#define AXUIElementCopyAttributeValue test_copy_attr
#define CFRetain test_cf_retain
#define CFRelease test_cf_release
#include "../src/menubar/native-overview.c"
#undef CFRelease
#undef CFRetain
#undef AXUIElementCopyAttributeValue
#undef AXObserverAddNotification
#undef AXObserverGetRunLoopSource
#undef AXUIElementSetMessagingTimeout
#undef AXUIElementCreateApplication
#undef AXObserverCreate
#undef objc_getClass

static id
fake_running_apps(id self, SEL cmd, id bundle)
{
	id app;

	(void)self;
	(void)cmd;
	if (!bundle ||
	    !CFEqual((CFStringRef)bundle, CFSTR("com.apple.dock")) ||
	    fake_dock_pid <= 0)
		return MSG(id, (id)objc_getClass("NSArray"), "array");
	app = MSG(id, MSG(id, (id)fake_app_cls, "alloc"), "init");
	app = MSG(id, app, "autorelease");
	return MSG2(id, (id)objc_getClass("NSArray"),
	            "arrayWithObjects:count:", id *, &app, unsigned long, 1UL);
}

static void
wait_sem(dispatch_semaphore_t s)
{
	int spins = 0;

	while (dispatch_semaphore_wait(s, DISPATCH_TIME_NOW) != 0) {
		CHECK(spins++ < 400);
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.005, 0);
	}
}

static void
drain_main_queue(void)
{
	__block int done = 0;

	dispatch_async(dispatch_get_main_queue(), ^{
	  done = 1;
	});
	while (!done)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.005, 0);
}

static void
wait_pending(void)
{
	int spins = 0;

	while (pend != NULL) {
		CHECK(spins++ < 400);
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.005, 0);
	}
	drain_main_queue();
}

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	CFRunLoopSourceContext ctx = { 0 };
	struct mkd_overview ov = { 0 };
	__block int changed_calls = 0, last_active = -1, saw_one = 0;
	Class meta;

	fake_app_cls = mkd_class_allocate(objc_getClass("NSObject"),
	                                   "FakeRunningApp_", &fake_app_cls);
	CHECK(fake_app_cls != Nil);
	meta = object_getClass((id)fake_app_cls);
	CHECK(mkd_class_method(meta,
	                        "runningApplicationsWithBundleIdentifier:",
	                        (IMP)fake_running_apps, "@@:@") &&
	      mkd_class_method(fake_app_cls, "processIdentifier",
	                        (IMP)fake_process_id, "i@:"));
	objc_registerClassPair(fake_app_cls);

	fake_source = CFRunLoopSourceCreate(NULL, 0, &ctx);
	probe_entered = dispatch_semaphore_create(0);
	probe_proceed = dispatch_semaphore_create(0);

	/* Partial AXObserverAddNotification failure must clean up completely.
	 */
	fake_dock_pid = 100;
	fail_add_at = 3;
	add_calls = 0;
	mkd_overview_start(&ov, 0, ^(int active) {
	  changed_calls++;
	  last_active = active;
	  if (active)
		  saw_one = 1;
	});
	wait_pending();
	check_that(ov.observer == NULL && ov.application == NULL &&
	                   ov.pid == 0 && !mkd_overview_active(&ov) &&
	                   !CFRunLoopContainsSource(CFRunLoopGetMain(),
	                                            fake_source,
	                                            kCFRunLoopCommonModes) &&
	                   !live_observers && !live_apps,
	           "AXObserverAddNotification failure tears down partial "
	           "observer without keeping a half-registered state");

	/* Subsequent refresh succeeds once notifications register cleanly. */
	fail_add_at = 0;
	add_calls = 0;
	already_at = 2;
	mkd_overview_refresh(&ov, 0);
	wait_pending();
	check_that(ov.observer != NULL && ov.pid == 100 && add_calls == 4 &&
	                   CFRunLoopContainsSource(CFRunLoopGetMain(),
	                                           fake_source,
	                                           kCFRunLoopCommonModes),
	           "Overview attaches after earlier registration failure and "
	           "accepts kAXErrorNotificationAlreadyRegistered");
	already_at = 0;

	/* Stale probe_children cannot overwrite a live AXExposeExit. */
	fake_dock_pid = 101;
	probe_blocks = 1;
	probe_result = 1;
	changed_calls = 0;
	saw_one = 0;
	mkd_overview_refresh(&ov, 0);
	wait_sem(probe_entered);
	last_callback(ov.observer, ov.application, CFSTR("AXExposeExit"), &ov);
	probe_blocks = 0;
	dispatch_semaphore_signal(probe_proceed);
	wait_pending();
	check_that(!mkd_overview_active(&ov) && !saw_one &&
	                   changed_calls == 0,
	           "Live AXExposeExit bumps generation so in-flight probe "
	           "cannot latch showing = 1");

	/* Show followed by Exit while probe is in-flight also stays at 0. */
	fake_dock_pid = 102;
	probe_blocks = 1;
	probe_result = 1;
	changed_calls = 0;
	mkd_overview_refresh(&ov, 0);
	wait_sem(probe_entered);
	last_callback(ov.observer, ov.application,
	              CFSTR("AXExposeShowAllWindows"), &ov);
	check_that(mkd_overview_active(&ov) == 1,
	           "Live AXExposeShowAllWindows marks overview active");
	last_callback(ov.observer, ov.application, CFSTR("AXExposeExit"), &ov);
	probe_blocks = 0;
	dispatch_semaphore_signal(probe_proceed);
	wait_pending();
	check_that(!mkd_overview_active(&ov) && last_active == 0 &&
	                   changed_calls == 2,
	           "Show then Exit invalidates in-flight probe cleanly");

	/* Uninterrupted async probe seeds active Mission Control. */
	fake_dock_pid = 103;
	probe_result = 1;
	changed_calls = 0;
	mkd_overview_refresh(&ov, 0);
	wait_pending();
	check_that(mkd_overview_active(&ov) == 1 && changed_calls == 1,
	           "Uninterrupted async probe seeds active Mission Control");

	/* Same-PID refresh keeps showing = 1, while wake reattach clears
	 * stuck showing = 1 and rebuilds the Dock observer. */
	probe_result = 0;
	add_calls = 0;
	changed_calls = 0;
	mkd_overview_refresh(&ov, 0);
	wait_pending();
	check_that(mkd_overview_active(&ov) == 1 && add_calls == 0 &&
	                   changed_calls == 0,
	           "Same-PID refresh preserves existing observer");
	mkd_overview_reattach(&ov, 0);
	wait_pending();
	check_that(!mkd_overview_active(&ov) && ov.observer != NULL &&
	                   ov.pid == 103 && add_calls == 4 &&
	                   changed_calls == 1 && last_active == 0,
	           "Wake reattach clears stuck overview and rebuilds observer "
	           "when Dock PID is unchanged");

	/* Dock exit clears showing = 1 and tears down the dead observer. */
	fake_dock_pid = 0;
	mkd_overview_refresh(&ov, 0);
	check_that(!mkd_overview_active(&ov) && ov.observer == NULL &&
	                   ov.pid == 0 && last_active == 0 &&
	                   !live_observers && !live_apps,
	           "Dock exit refresh resets active overview and observer");

	mkd_overview_stop(&ov);
	CFRelease(fake_source);
	dispatch_release(probe_entered);
	dispatch_release(probe_proceed);
	objc_autoreleasePoolPop(pool);
	return check_finish("Native overview observer");
}
