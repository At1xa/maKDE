#include <CoreFoundation/CoreFoundation.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/panel/ready.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static int
channel(void)
{
	int pair[2], input;

	CHECK(!pipe(pair));
	input = fcntl(pair[0], F_DUPFD_CLOEXEC, 10);
	CHECK(input >= 10);
	CHECK(!close(pair[0]));
	CHECK(dup2(pair[1], 3) == 3);
	CHECK(!close(pair[1]));
	CHECK(!fcntl(input, F_SETFL, O_NONBLOCK));
	CHECK(!setenv("MAK4_PANEL_READY_FD", "3", 1));
	return input;
}

int
main(void)
{
	char bytes[8];
	int input;

	input = channel();
	mak4_panel_serving_schedule();
	mak4_panel_serving_schedule();
	mak4_panel_ready();
	CHECK(read(input, bytes, sizeof(bytes)) < 0 && errno == EAGAIN);
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
	CHECK(read(input, bytes, sizeof(bytes)) == 2);
	CHECK(!memcmp(bytes, "SR", 2));
	CHECK(!getenv("MAK4_PANEL_READY_FD"));
	CHECK(read(input, bytes, sizeof(bytes)) == 0);
	CHECK(!close(input));

	input = channel();
	mak4_panel_serving_schedule();
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
	CHECK(read(input, bytes, sizeof(bytes)) == 1 && bytes[0] == 'S');
	CHECK(getenv("MAK4_PANEL_READY_FD"));
	mak4_panel_ready();
	CHECK(read(input, bytes, sizeof(bytes)) == 1 && bytes[0] == 'R');
	CHECK(!close(input));

	input = channel();
	mak4_panel_ready_hold();
	mak4_panel_serving_schedule();
	mak4_panel_ready();
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
	CHECK(read(input, bytes, sizeof(bytes)) == 1 && bytes[0] == 'S');
	CHECK(read(input, bytes, sizeof(bytes)) < 0 && errno == EAGAIN);
	mak4_panel_ready_release();
	CHECK(read(input, bytes, sizeof(bytes)) == 1 && bytes[0] == 'R');
	mak4_panel_ready_release();
	CHECK(read(input, bytes, sizeof(bytes)) == 0);
	CHECK(!close(input));

	input = channel();
	mak4_panel_ready_dock(1);
	mak4_panel_ready_hold();
	mak4_panel_serving();
	mak4_panel_ready();
	CHECK(read(input, bytes, sizeof(bytes)) == 1 && bytes[0] == 'S');
	mak4_panel_ready_release();
	CHECK(read(input, bytes, sizeof(bytes)) < 0 && errno == EAGAIN);
	mak4_panel_ready_dock(0);
	CHECK(read(input, bytes, sizeof(bytes)) == 1 && bytes[0] == 'R');
	CHECK(!close(input));

	input = channel();
	mak4_panel_ready_dock(1);
	mak4_panel_ready_dock(0);
	CHECK(read(input, bytes, sizeof(bytes)) < 0 && errno == EAGAIN);
	mak4_panel_ready();
	CHECK(read(input, bytes, sizeof(bytes)) == 1 && bytes[0] == 'R');
	CHECK(!close(input));

	input = channel();
	mak4_panel_ready_hold();
	mak4_panel_ready_dock(1);
	mak4_panel_ready();
	mak4_panel_ready_dock(0);
	CHECK(read(input, bytes, sizeof(bytes)) < 0 && errno == EAGAIN);
	mak4_panel_ready_release();
	CHECK(read(input, bytes, sizeof(bytes)) == 1 && bytes[0] == 'R');
	CHECK(!close(input));
	puts("PASS: run-loop transport acknowledgement "
	    "precedes final readiness; Dock and status setup gate readiness");
	return 0;
}
