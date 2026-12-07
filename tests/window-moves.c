#include "helpers.h"
#include <ApplicationServices/ApplicationServices.h>
#include <dispatch/dispatch.h>

static AXError observer_create(pid_t, AXObserverCallback, AXObserverRef *);
static AXUIElementRef application_create(pid_t);
static AXError timeout_set(AXUIElementRef, float);
static CFRunLoopSourceRef observer_source(AXObserverRef);
static AXError notification_add(AXObserverRef, AXUIElementRef, CFStringRef,
                                void *);
static void release_cf(CFTypeRef);

static int live_observers, live_apps;

static void
release_cf(CFTypeRef obj)
{
	if (!obj)
		return;
	if (CFGetTypeID(obj) == CFStringGetTypeID())
		__atomic_sub_fetch(&live_observers, 1, __ATOMIC_RELEASE);
	else if (CFGetTypeID(obj) == CFNumberGetTypeID())
		__atomic_sub_fetch(&live_apps, 1, __ATOMIC_RELEASE);
	CFRelease(obj);
}

#define AXObserverCreate observer_create
#define AXUIElementCreateApplication application_create
#define AXUIElementSetMessagingTimeout timeout_set
#define AXObserverGetRunLoopSource observer_source
#define AXObserverAddNotification notification_add
#define CFRelease release_cf
#include "../src/panel/window-moves.c"
#undef CFRelease

static CFRunLoopSourceRef source;
static AXObserverCallback callback;
static dispatch_semaphore_t entered, proceed;
static int fail_observer, fail_application;
static pid_t blocked_pid, fail_pid, already_pid;
static unsigned fail_on_call, registrations;
static pid_t last_pid;

static AXError
observer_create(pid_t pid, AXObserverCallback fn, AXObserverRef *out)
{
	if (fail_observer)
		return kAXErrorFailure;
	__atomic_add_fetch(&live_observers, 1, __ATOMIC_RELAXED);
	last_pid = pid;
	callback = fn;
	*out = (AXObserverRef)CFStringCreateWithFormat(
		NULL, NULL, CFSTR("observer %d"), pid);
	return kAXErrorSuccess;
}

static AXUIElementRef
application_create(pid_t pid)
{
	if (fail_application)
		return NULL;
	__atomic_add_fetch(&live_apps, 1, __ATOMIC_RELAXED);
	return (AXUIElementRef)CFNumberCreate(NULL, kCFNumberIntType, &pid);
}

static AXError
timeout_set(AXUIElementRef app, float timeout)
{
	CHECK(app && timeout == 0.5f);
	return kAXErrorSuccess;
}

static CFRunLoopSourceRef
observer_source(AXObserverRef observer)
{
	CHECK(observer);
	return source;
}

static AXError
notification_add(AXObserverRef observer, AXUIElementRef app, CFStringRef name,
                 void *context)
{
	static CFStringRef const expected[6] = {
		NULL,
	};
	pid_t pid = 0;
	unsigned n = 0;
	int match = 0;
	size_t i;

	CHECK(observer && app && name && context);
	(void)expected;
	for (i = 0; i < 6; i++) {
		CFStringRef opts[6];

		opts[0] = kAXWindowMovedNotification;
		opts[1] = kAXWindowResizedNotification;
		opts[2] = kAXWindowCreatedNotification;
		opts[3] = kAXWindowMiniaturizedNotification;
		opts[4] = kAXWindowDeminiaturizedNotification;
		opts[5] = kAXUIElementDestroyedNotification;
		if (CFEqual(name, opts[i])) {
			match = 1;
			n = (unsigned)i + 1;
			break;
		}
	}
	CHECK(match);
	CHECK(CFNumberGetValue((CFNumberRef)app, kCFNumberIntType, &pid));
	__atomic_add_fetch(&registrations, 1, __ATOMIC_RELAXED);
	if (pid == blocked_pid && n == 1) {
		dispatch_semaphore_signal(entered);
		dispatch_semaphore_wait(proceed, DISPATCH_TIME_FOREVER);
	}
	if (pid == fail_pid && n == fail_on_call)
		return kAXErrorCannotComplete;
	if (pid == already_pid)
		return kAXErrorNotificationAlreadyRegistered;
	return kAXErrorSuccess;
}

static void
wait_registration(struct watch *watch)
{
	double deadline = CFAbsoluteTimeGetCurrent() + 2;

	while (watch->registering) {
		CHECK(CFAbsoluteTimeGetCurrent() < deadline);
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.005, 0);
	}
}

static void
wait_all_released(void)
{
	double deadline = CFAbsoluteTimeGetCurrent() + 2;

	while (__atomic_load_n(&live_observers, __ATOMIC_ACQUIRE) > 0 ||
	       __atomic_load_n(&live_apps, __ATOMIC_ACQUIRE) > 0) {
		CHECK(CFAbsoluteTimeGetCurrent() < deadline);
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.005, 0);
	}
}

int
main(void)
{
	CFRunLoopSourceContext context = { 0 };
	struct mak4_window_moves *moves;
	struct watch *watch, *w1, *w2;
	__block unsigned changes = 0;
	__block int armed = 0;
	__block struct mak4_window_moves *self;
	double deadline;

	source = CFRunLoopSourceCreate(NULL, 0, &context);
	entered = dispatch_semaphore_create(0);
	proceed = dispatch_semaphore_create(0);
	moves = mak4_window_moves_create(^{
	  changes++;
	});
	mak4_window_moves_watch(moves, 0);
	mak4_window_moves_watch(moves, getpid());
	CHECK(!mak4_window_moves_count(moves));
	fail_observer = 1;
	mak4_window_moves_watch(moves, 12345);
	CHECK(!mak4_window_moves_count(moves));
	fail_observer = 0;
	fail_application = 1;
	mak4_window_moves_watch(moves, 12345);
	CHECK(!mak4_window_moves_count(moves) && !live_observers &&
	      !live_apps);
	fail_application = 0;
	blocked_pid = 12345;
	mak4_window_moves_watch(moves, 12345);
	watch = moves->head;
	CHECK(mak4_window_moves_count(moves) == 1 && last_pid == 12345);
	mak4_window_moves_watch(moves, 12345);
	CHECK(mak4_window_moves_count(moves) == 1);
	CHECK(!dispatch_semaphore_wait(
		entered, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)));
	callback(watch->observer, watch->application, CFSTR("moved"), watch);
	CHECK(changes == 1);
	mak4_window_moves_forget(moves, 54321);
	CHECK(mak4_window_moves_count(moves) == 1);
	mak4_window_moves_forget(moves, 12345);
	CHECK(!mak4_window_moves_count(moves));
	callback(watch->observer, watch->application, CFSTR("moved"), watch);
	CHECK(changes == 1);
	mak4_window_moves_destroy(moves);
	dispatch_semaphore_signal(proceed);
	wait_all_released();
	CHECK(__atomic_load_n(&registrations, __ATOMIC_ACQUIRE) == 6);

	moves = mak4_window_moves_create(^{
	  changes++;
	});
	mak4_window_moves_watch(moves, 12345);
	watch = moves->head;
	CHECK(!dispatch_semaphore_wait(
		entered, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)));
	mak4_window_moves_destroy(moves);
	CHECK(!CFRunLoopContainsSource(CFRunLoopGetMain(), source,
	                               kCFRunLoopCommonModes));
	callback(watch->observer, watch->application, CFSTR("moved"), watch);
	CHECK(changes == 1);
	dispatch_semaphore_signal(proceed);
	wait_all_released();
	CHECK(__atomic_load_n(&registrations, __ATOMIC_ACQUIRE) == 12);

	/* Concurrent registration: slow PID never blocks another PID. */
	moves = mak4_window_moves_create(^{
	  changes++;
	});
	mak4_window_moves_watch(moves, 12345);
	w1 = moves->head;
	CHECK(!dispatch_semaphore_wait(
		entered, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)));
	mak4_window_moves_watch(moves, 22222);
	w2 = moves->head;
	CHECK(w2 != w1 && mak4_window_moves_count(moves) == 2);
	wait_registration(w2);
	CHECK(changes == 2);
	blocked_pid = 0;
	dispatch_semaphore_signal(proceed);
	wait_registration(w1);
	CHECK(changes == 3);
	mak4_window_moves_destroy(moves);
	wait_all_released();

	/* Failed AXObserverAddNotification unlinks PID so retries work. */
	changes = 0;
	moves = mak4_window_moves_create(^{
	  changes++;
	});
	fail_pid = 33333;
	fail_on_call = 2;
	mak4_window_moves_watch(moves, 33333);
	wait_all_released();
	CHECK(!mak4_window_moves_count(moves) && changes == 0 &&
	      !CFRunLoopContainsSource(CFRunLoopGetMain(), source,
	                               kCFRunLoopCommonModes));

	fail_pid = 0;
	mak4_window_moves_watch(moves, 33333);
	wait_registration(moves->head);
	CHECK(mak4_window_moves_count(moves) == 1 && changes == 1);

	already_pid = 44444;
	mak4_window_moves_watch(moves, 44444);
	wait_registration(moves->head);
	CHECK(mak4_window_moves_count(moves) == 2 && changes == 2);
	already_pid = 0;
	mak4_window_moves_forget(moves, 33333);
	CHECK(mak4_window_moves_count(moves) == 1);
	mak4_window_moves_destroy(moves);
	wait_all_released();

	/* A callback may destroy its own owner (notify and completion). */
	self = mak4_window_moves_create(^{
	  if (armed) {
		  mak4_window_moves_destroy(self);
		  self = NULL;
	  }
	});
	mak4_window_moves_watch(self, 12345);
	watch = self->head;
	wait_registration(watch);
	armed = 1;
	callback(watch->observer, watch->application, CFSTR("moved"), watch);
	CHECK(!self);
	wait_all_released();

	self = mak4_window_moves_create(^{
	  mak4_window_moves_destroy(self);
	  self = NULL;
	});
	mak4_window_moves_watch(self, 12345);
	deadline = CFAbsoluteTimeGetCurrent() + 2;
	while (self) {
		CHECK(CFAbsoluteTimeGetCurrent() < deadline);
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.005, 0);
	}
	wait_all_released();

	CFRelease(source);
	dispatch_release(entered);
	dispatch_release(proceed);
	puts("PASS: C window-watch lifecycle, concurrency, and failure retry");
	return 0;
}
