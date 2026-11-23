#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <notify.h>

#include "../src/panel/reveal-events.h"

static char name[128];
static int received, nested, observed, complete;
static double sent, latency;

static void
posted(CFRunLoopTimerRef timer, void *context)
{
	(void)timer; (void)context;
	sent = CFAbsoluteTimeGetCurrent();
	CHECK(notify_post(name) == NOTIFY_STATUS_OK);
}
static void delivery(void) { latency = CFAbsoluteTimeGetCurrent() - sent; received++; observed = nested; }

static void
track(CFStringRef mode)
{
	CFRunLoopTimerContext context = {0};
	CFRunLoopTimerRef timer = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + .02, 0, 0, 0, posted, &context);
	CFAbsoluteTime end = CFAbsoluteTimeGetCurrent() + .25;

	nested = 1;
	CFRunLoopAddTimer(CFRunLoopGetMain(), timer, mode);
	while (!received && CFAbsoluteTimeGetCurrent() < end) CFRunLoopRunInMode(mode, .005, 0);
	CFRunLoopTimerInvalidate(timer); CFRelease(timer);
	nested = 0;
}

static void
run_mode(CFStringRef mode)
{
	CFAbsoluteTime end = CFAbsoluteTimeGetCurrent() + 1;

	received = observed = complete = 0;
	dispatch_async(dispatch_get_main_queue(), ^{ track(mode); complete = 1; });
	while ((!complete || !received) && CFAbsoluteTimeGetCurrent() < end)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .005, 0);
	CHECK(complete && received);
}

int
main(void)
{
	__block struct mak4_reveal_events *events;
	CFStringRef modes[] = { kCFRunLoopDefaultMode, CFSTR("NSEventTrackingRunLoopMode"), CFSTR("NSModalPanelRunLoopMode") };
	int token;
	CFAbsoluteTime end;

	snprintf(name, sizeof(name), "org.mak4.reveal.fixture.%d", getpid());
	CHECK(notify_register_dispatch(name, &token, dispatch_get_main_queue(), ^(int t) { (void)t; delivery(); }) == NOTIFY_STATUS_OK);
	run_mode(kCFRunLoopDefaultMode);
	printf("dispatch reveal %.3fms nested=%d\n", latency * 1000, observed);
	CHECK(!observed);
	notify_cancel(token);
	for (unsigned i = 0; i < TEST_LEN(modes); i++) {
		events = mak4_reveal_events_start(name, ^{ delivery(); });
		CHECK(events);
		run_mode(modes[i]);
		printf("native reveal %.3fms nested=%d\n", latency * 1000, observed);
		CHECK(observed && latency < .1);
		mak4_reveal_events_stop(events);
	}
	events = mak4_reveal_events_start(name, ^{ mak4_reveal_events_stop(events); delivery(); });
	CHECK(events);
	received = 0;
	CHECK(notify_post(name) == NOTIFY_STATUS_OK);
	end = CFAbsoluteTimeGetCurrent() + 1;
	while (!received && CFAbsoluteTimeGetCurrent() < end) CFRunLoopRunInMode(kCFRunLoopDefaultMode, .005, 0);
	CHECK(received);
	puts("PASS: native reveal during nested run loops and callback retirement");
	return 0;
}
