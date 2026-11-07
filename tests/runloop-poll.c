#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "../src/panel/runloop-poll.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	CFRunLoopSourceContext context = {0};
	CFRunLoopSourceRef source;
	CFRunLoopRef loop = CFRunLoopGetCurrent();
	__block int nested = 0;

	source = CFRunLoopSourceCreate(NULL, 0, &context);
	CHECK(source);
	CFRunLoopAddSource(loop, source, kCFRunLoopDefaultMode);
	CFRunLoopPerformBlock(loop, kCFRunLoopDefaultMode, ^{
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .02, true);
		nested = 1;
	});
	/* A timed outer run hangs here after the nested run returns. */
	alarm(2);
	mak4_runloop_poll();
	CHECK(nested);
	CFRunLoopPerformBlock(loop, kCFRunLoopDefaultMode, ^{ nested = 2; });
	mak4_runloop_poll();
	CHECK(nested == 2);
	alarm(0);
	CFRunLoopRemoveSource(loop, source, kCFRunLoopDefaultMode);
	CFRelease(source);
	puts("PASS: nested run-loop work returns to polling "
	    "and later work runs");
	return 0;
}
