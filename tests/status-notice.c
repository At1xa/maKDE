#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/status-notice.h"

#define CHECK(x) do { if (!(x)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
        exit(1); } } while (0)

static void
drain(void)
{
	dispatch_async(dispatch_get_main_queue(), ^{
		dispatch_async(dispatch_get_main_queue(), ^{
			CFRunLoopStop(CFRunLoopGetMain());
		});
	});
	CFRunLoopRun();
}

int
main(void)
{
	struct mak4_status_notice *old, *next;
	__block struct mak4_status_notice *self;
	__block unsigned calls = 0;
	unsigned i;

	CHECK(!mak4_status_notice_create(NULL));
	old = mak4_status_notice_create(^{ ++calls; });
	CHECK(old);
	for (i = 0; i < 1000; i++)
		mak4_status_notice_receive(0, NULL, 0, old);
	drain();
	CHECK(calls == 1);
	mak4_status_notice_receive(0, NULL, 0, old);
	mak4_status_notice_stop(old);
	next = mak4_status_notice_create(^{ calls += 10; });
	CHECK(next);
	mak4_status_notice_receive(0, NULL, 0, next);
	drain();
	CHECK(calls == 11);
	mak4_status_notice_stop(next);

	old = mak4_status_notice_create(^{ ++calls; });
	CHECK(old);
	mak4_status_notice_receive(0, NULL, 0, old);
	dispatch_async(dispatch_get_main_queue(), ^{
		mak4_status_notice_stop(old);
	});
	drain();
	CHECK(calls == 11);

	self = mak4_status_notice_create(^{
		++calls;
		mak4_status_notice_stop(self);
		self = NULL;
	});
	CHECK(self);
	mak4_status_notice_receive(0, NULL, 0, self);
	drain();
	CHECK(!self && calls == 12);
	old = mak4_status_notice_create(^{ ++calls; });
	CHECK(old);
	dispatch_apply(1000, dispatch_get_global_queue(0, 0), ^(size_t i) {
		(void)i;
		mak4_status_notice_receive(0, NULL, 0, old);
	});
	drain();
	CHECK(calls == 13);
	mak4_status_notice_stop(old);
	puts("PASS: notification bursts, stopped queued delivery, restart "
	    "and callback-owned cancellation");
	return 0;
}
