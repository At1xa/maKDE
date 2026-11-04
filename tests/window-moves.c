#include <ApplicationServices/ApplicationServices.h>
#include <dispatch/dispatch.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static AXError observer_create(pid_t, AXObserverCallback, AXObserverRef *);
static AXUIElementRef application_create(pid_t);
static AXError timeout_set(AXUIElementRef, float);
static CFRunLoopSourceRef observer_source(AXObserverRef);
static AXError notification_add(AXObserverRef, AXUIElementRef, CFStringRef,
    void *);

#define AXObserverCreate observer_create
#define AXUIElementCreateApplication application_create
#define AXUIElementSetMessagingTimeout timeout_set
#define AXObserverGetRunLoopSource observer_source
#define AXObserverAddNotification notification_add
#include "../src/panel/window-moves.c"

static CFRunLoopSourceRef source;
static AXObserverCallback callback;
static dispatch_semaphore_t entered, proceed;
static int fail_observer, fail_application;
static unsigned registrations, block_at;
static pid_t last_pid;

static AXError
observer_create(pid_t pid, AXObserverCallback fn, AXObserverRef *out)
{
	if (fail_observer)
		return kAXErrorFailure;
	last_pid = pid;
	callback = fn;
	*out = (AXObserverRef)CFStringCreateWithFormat(NULL, NULL,
	    CFSTR("observer %d"), pid);
	return kAXErrorSuccess;
}

static AXUIElementRef
application_create(pid_t pid)
{
	return fail_application ? NULL :
	    (AXUIElementRef)CFNumberCreate(NULL, kCFNumberIntType, &pid);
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
	CFStringRef expected[] = {
	    kAXWindowMovedNotification, kAXWindowResizedNotification,
	    kAXWindowCreatedNotification, kAXWindowMiniaturizedNotification,
	    kAXWindowDeminiaturizedNotification,
	    kAXFocusedWindowChangedNotification};

	CHECK(observer && app && name && context);
	CHECK(CFEqual(name, expected[registrations % 6]));
	registrations++;
	if (registrations == block_at) {
		dispatch_semaphore_signal(entered);
		dispatch_semaphore_wait(proceed, DISPATCH_TIME_FOREVER);
	}
	return kAXErrorSuccess;
}

static void
wait_registration(struct watch *watch)
{
	double deadline = CFAbsoluteTimeGetCurrent() + 2;

	while (watch->registering) {
		CHECK(CFAbsoluteTimeGetCurrent() < deadline);
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0);
	}
}

static void
settle(void)
{
	/* Drain serial registration, then main-queue cleanup. */
	struct mak4_window_moves *moves;

	moves = mak4_window_moves_create(^{});
	mak4_window_moves_watch(moves, 99999);
	wait_registration(moves->head);
	mak4_window_moves_destroy(moves);
}

int
main(void)
{
	CFRunLoopSourceContext context = {0};
	struct mak4_window_moves *moves;
	struct watch *watch;
	__block unsigned changes = 0;
	__block struct mak4_window_moves *self;

	source = CFRunLoopSourceCreate(NULL, 0, &context);
	entered = dispatch_semaphore_create(0);
	proceed = dispatch_semaphore_create(0);
	moves = mak4_window_moves_create(^{ changes++; });
	mak4_window_moves_watch(moves, 0);
	mak4_window_moves_watch(moves, getpid());
	CHECK(!mak4_window_moves_count(moves));
	fail_observer = 1;
	mak4_window_moves_watch(moves, 12345);
	CHECK(!mak4_window_moves_count(moves));
	fail_observer = 0;
	fail_application = 1;
	mak4_window_moves_watch(moves, 12345);
	CHECK(!mak4_window_moves_count(moves));
	fail_application = 0;
	block_at = 1;
	mak4_window_moves_watch(moves, 12345);
	watch = moves->head;
	CHECK(mak4_window_moves_count(moves) == 1 && last_pid == 12345);
	mak4_window_moves_watch(moves, 12345);
	CHECK(mak4_window_moves_count(moves) == 1);
	CHECK(!dispatch_semaphore_wait(entered,
	    dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)));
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
	settle();
	CHECK(registrations == 12);

	block_at = 13;
	moves = mak4_window_moves_create(^{ changes++; });
	mak4_window_moves_watch(moves, 12345);
	watch = moves->head;
	CHECK(!dispatch_semaphore_wait(entered,
	    dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)));
	mak4_window_moves_destroy(moves);
	CHECK(!CFRunLoopContainsSource(CFRunLoopGetMain(), source,
	    kCFRunLoopCommonModes));
	callback(watch->observer, watch->application, CFSTR("moved"), watch);
	CHECK(changes == 1);
	dispatch_semaphore_signal(proceed);
	settle();
	CHECK(registrations == 24);

	moves = mak4_window_moves_create(^{ changes++; });
	mak4_window_moves_watch(moves, 12345);
	watch = moves->head;
	wait_registration(watch);
	CHECK(registrations == 30);
	mak4_window_moves_forget(moves, 12345);
	CHECK(!mak4_window_moves_count(moves));
	mak4_window_moves_destroy(moves);

	/* A callback may destroy its own owner. */
	self = mak4_window_moves_create(^{
		mak4_window_moves_destroy(self);
		self = NULL;
	});
	mak4_window_moves_watch(self, 12345);
	watch = self->head;
	wait_registration(watch);
	callback(watch->observer, watch->application, CFSTR("moved"), watch);
	CHECK(!self);
	settle();
	CFRelease(source);
	dispatch_release(entered);
	dispatch_release(proceed);
	puts("PASS: C window-watch lifecycle and pending cancellation");
	return 0;
}
