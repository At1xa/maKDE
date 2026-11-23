#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include "../src/panel/ready.h"

static int
channel(void)
{
	int pair[2], input;

	CHECK(!pipe(pair));
	input = fcntl(pair[0], F_DUPFD_CLOEXEC, 10);
	CHECK(input >= 10 && !close(pair[0]) && dup2(pair[1], 3) == 3 && !close(pair[1]));
	CHECK(!fcntl(input, F_SETFL, O_NONBLOCK) && !setenv("MAK4_PANEL_READY_FD", "3", 1));
	return input;
}

static void
expect_bytes(int fd, const char *want)
{
	char bytes[8];
	size_t n = strlen(want);

	if (!n) {
		CHECK(read(fd, bytes, sizeof(bytes)) < 0 && errno == EAGAIN);
		return;
	}
	CHECK(read(fd, bytes, sizeof(bytes)) == (ssize_t)n && !memcmp(bytes, want, n));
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
	expect_bytes(input, "");
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
	expect_bytes(input, "SR");
	CHECK(!getenv("MAK4_PANEL_READY_FD") && read(input, bytes, sizeof(bytes)) == 0 &&
	    !close(input));

	input = channel();
	mak4_panel_serving_schedule();
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
	expect_bytes(input, "S");
	CHECK(getenv("MAK4_PANEL_READY_FD"));
	mak4_panel_ready();
	expect_bytes(input, "R");
	CHECK(!close(input));

	input = channel();
	mak4_panel_ready_hold();
	mak4_panel_serving_schedule();
	mak4_panel_ready();
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
	expect_bytes(input, "S");
	expect_bytes(input, "");
	mak4_panel_ready_release();
	expect_bytes(input, "R");
	mak4_panel_ready_release();
	CHECK(read(input, bytes, sizeof(bytes)) == 0 && !close(input));

	input = channel();
	mak4_panel_ready_dock(1);
	mak4_panel_ready_hold();
	mak4_panel_serving();
	mak4_panel_ready();
	expect_bytes(input, "S");
	mak4_panel_ready_release();
	expect_bytes(input, "");
	mak4_panel_ready_dock(0);
	expect_bytes(input, "R");
	CHECK(!close(input));

	input = channel();
	mak4_panel_ready_dock(1);
	mak4_panel_ready_dock(0);
	expect_bytes(input, "");
	mak4_panel_ready();
	expect_bytes(input, "R");
	CHECK(!close(input));

	input = channel();
	mak4_panel_ready_hold();
	mak4_panel_ready_dock(1);
	mak4_panel_ready();
	mak4_panel_ready_dock(0);
	expect_bytes(input, "");
	mak4_panel_ready_release();
	expect_bytes(input, "R");
	CHECK(!close(input));
	puts("PASS: run-loop transport acknowledgement "
	    "precedes final readiness; Dock and status setup gate readiness");
	return 0;
}
