#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <notify.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "../src/panel/reveal-events.h"

#define CHECK(e) do { if (!(e)) { \
	fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); exit(1); \
} } while (0)

static char name[128];
static int received, nested, observed;
static double sent, latency;

static void
posted(CFRunLoopTimerRef timer, void *context)
{
	(void)timer;
	(void)context;
	sent = CFAbsoluteTimeGetCurrent();
	CHECK(notify_post(name) == NOTIFY_STATUS_OK);
}

static void
delivery(void)
{
	latency = CFAbsoluteTimeGetCurrent() - sent;
	received++;
	observed = nested;
}

static void
track(CFStringRef mode)
{
	CFRunLoopTimerContext context = {0};
	CFRunLoopTimerRef timer;
	CFAbsoluteTime end;

	nested = 1;
	timer = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + .02,
	    0, 0, 0, posted, &context);
	CFRunLoopAddTimer(CFRunLoopGetMain(), timer, mode);
	end = CFAbsoluteTimeGetCurrent() + .25;
	while (!received && CFAbsoluteTimeGetCurrent() < end)
		CFRunLoopRunInMode(mode, .005, 0);
	CFRunLoopTimerInvalidate(timer);
	CFRelease(timer);
	nested = 0;
}

int
main(void)
{
	__block struct mak4_reveal_events *events;
	CFStringRef modes[] = {kCFRunLoopDefaultMode,
	    CFSTR("NSEventTrackingRunLoopMode"), CFSTR("NSModalPanelRunLoopMode")};
	unsigned i;
	int token;
	CFAbsoluteTime end;
	__block int complete = 0;

	snprintf(name, sizeof(name), "org.mak4.reveal.fixture.%d", getpid());
	CHECK(notify_register_dispatch(name, &token, dispatch_get_main_queue(),
	    ^(int t) { (void)t; delivery(); }) == NOTIFY_STATUS_OK);
	dispatch_async(dispatch_get_main_queue(), ^{
		track(kCFRunLoopDefaultMode);
		complete = 1;
	});
	end = CFAbsoluteTimeGetCurrent() + 1;
	while ((!complete || !received) && CFAbsoluteTimeGetCurrent() < end)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .005, 0);
	CHECK(complete && received);
	printf("dispatch reveal %.3fms nested=%d\n", latency * 1000, observed);
	CHECK(!observed);
	notify_cancel(token);
	for (i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
		CFStringRef mode = modes[i];

		received = observed = complete = 0;
		events = mak4_reveal_events_start(name, ^{ delivery(); });
		CHECK(events);
		dispatch_async(dispatch_get_main_queue(), ^{
			track(mode);
			complete = 1;
		});
		end = CFAbsoluteTimeGetCurrent() + 1;
		while ((!complete || !received) && CFAbsoluteTimeGetCurrent() < end)
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .005, 0);
		CHECK(complete && received);
		printf("native reveal %.3fms nested=%d\n", latency * 1000, observed);
		CHECK(observed && latency < .1);
		mak4_reveal_events_stop(events);
	}
	events = mak4_reveal_events_start(name, ^{
		mak4_reveal_events_stop(events);
		delivery();
	});
	CHECK(events);
	received = 0;
	CHECK(notify_post(name) == NOTIFY_STATUS_OK);
	end = CFAbsoluteTimeGetCurrent() + 1;
	while (!received && CFAbsoluteTimeGetCurrent() < end)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .005, 0);
	CHECK(received);
	puts("PASS: native reveal during nested run loops and callback retirement");
	return 0;
}
