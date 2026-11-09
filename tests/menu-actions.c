#include <ApplicationServices/ApplicationServices.h>
#include <dispatch/dispatch.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/menu-actions.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned presses, cancels, reads, timeouts;
static CFTypeRef last;
static int blocked;
static dispatch_semaphore_t entered, releasepress, cancelled;

static dispatch_time_t
deadline(void)
{
	return dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC);
}

static AXError
attribute(AXUIElementRef element, CFStringRef key, CFTypeRef *value)
{
	const void *children[] = {CFSTR("opened menu")};

	CHECK(element);
	CHECK(CFEqual(key, kAXChildrenAttribute));
	pthread_mutex_lock(&lock);
	reads++;
	pthread_mutex_unlock(&lock);
	*value = CFArrayCreate(NULL, children, 1, &kCFTypeArrayCallBacks);
	CHECK(*value);
	return kAXErrorSuccess;
}

static AXError
perform(AXUIElementRef element, CFStringRef action)
{
	int press = CFEqual(action, kAXPressAction);

	pthread_mutex_lock(&lock);
	if (press) {
		presses++;
		last = element;
	} else {
		CHECK(CFEqual(action, kAXCancelAction));
		CHECK(CFEqual(element, CFSTR("opened menu")));
		cancels++;
	}
	pthread_mutex_unlock(&lock);
	if (press && blocked) {
		dispatch_semaphore_signal(entered);
		CHECK(!dispatch_semaphore_wait(releasepress, deadline()));
	}
	if (!press)
		dispatch_semaphore_signal(cancelled);
	return kAXErrorSuccess;
}

static AXError
timeout(AXUIElementRef element, float seconds)
{
	CHECK(element && seconds == 1.0);
	pthread_mutex_lock(&lock);
	timeouts++;
	pthread_mutex_unlock(&lock);
	return kAXErrorSuccess;
}

#define AXUIElementCopyAttributeValue attribute
#define AXUIElementPerformAction perform
#define AXUIElementSetMessagingTimeout timeout
#include "../src/panel/menu-actions.c"

static void
counts(unsigned expectedpresses, unsigned expectedcancels)
{
	pthread_mutex_lock(&lock);
	CHECK(presses == expectedpresses && cancels == expectedcancels);
	CHECK(reads == cancels && timeouts == presses);
	pthread_mutex_unlock(&lock);
}

int
main(void)
{
	struct mak4_menu_actions *actions;
	dispatch_queue_t queue;
	AXUIElementRef first, second;

	first = (AXUIElementRef)CFStringCreateWithCString(NULL, "first",
	    kCFStringEncodingUTF8);
	second = (AXUIElementRef)CFStringCreateWithCString(NULL, "second",
	    kCFStringEncodingUTF8);
	CHECK(first && second);
	entered = dispatch_semaphore_create(0);
	releasepress = dispatch_semaphore_create(0);
	cancelled = dispatch_semaphore_create(0);
	queue = dispatch_queue_create("mak4.menu-actions-test", NULL);
	actions = mak4_menu_actions_create(queue);
	CHECK(actions);
	dispatch_suspend(queue);
	mak4_menu_actions_press(actions, first);
	mak4_menu_actions_cancel(actions);
	dispatch_resume(queue);
	CHECK(mak4_menu_actions_wait(actions, deadline()));
	counts(0, 0);
	dispatch_suspend(queue);
	mak4_menu_actions_press(actions, first);
	mak4_menu_actions_press(actions, second);
	CFRelease(second);
	dispatch_resume(queue);
	CHECK(mak4_menu_actions_wait(actions, deadline()));
	counts(1, 0);
	CHECK(CFEqual(last, second));
	mak4_menu_actions_cancel(actions);
	CHECK(mak4_menu_actions_wait(actions, deadline()));
	counts(1, 1);
	CHECK(!dispatch_semaphore_wait(cancelled, deadline()));
	mak4_menu_actions_cancel(actions);
	CHECK(mak4_menu_actions_wait(actions, deadline()));
	counts(1, 1);
	dispatch_suspend(queue);
	mak4_menu_actions_press(actions, first);
	mak4_menu_actions_free(actions);
	dispatch_resume(queue);
	dispatch_sync(queue, ^{});
	counts(1, 1);
	/* A native AXPress may still be inside the owner's tracking loop. */
	blocked = 1;
	dispatch_release(queue);
	queue = dispatch_queue_create("mak4.menu-actions-concurrent",
	    DISPATCH_QUEUE_CONCURRENT);
	actions = mak4_menu_actions_create(queue);
	CHECK(actions);
	mak4_menu_actions_press(actions, first);
	CHECK(!dispatch_semaphore_wait(entered, deadline()));
	mak4_menu_actions_cancel(actions);
	CHECK(!dispatch_semaphore_wait(cancelled, deadline()));
	CHECK(!mak4_menu_actions_wait(actions, DISPATCH_TIME_NOW));
	mak4_menu_actions_free(actions);
	dispatch_semaphore_signal(releasepress);
	dispatch_barrier_sync(queue, ^{});
	dispatch_barrier_sync(queue, ^{});
	counts(2, 2);
	dispatch_release(queue);
	dispatch_release(entered);
	dispatch_release(releasepress);
	dispatch_release(cancelled);
	CFRelease(first);
	mak4_menu_actions_cancel(NULL);
	mak4_menu_actions_free(NULL);
	CHECK(mak4_menu_actions_wait(NULL, DISPATCH_TIME_NOW));
	puts("PASS: queued cancellation, latest press, independent native "
	    "cancellation and in-flight destruction");
	return 0;
}
