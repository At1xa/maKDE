/* Simulate a scene item without registering a system status window. */
#define TEST_FOUNDATION
#include <ApplicationServices/ApplicationServices.h>
#include <pthread.h>

#include "helpers.h"

static pid_t reported_owner;
static unsigned probes, empty_probes, timeouts;
static int completed, found, client;

static AXError
set_timeout(AXUIElementRef element, float seconds)
{
	CHECK(element && seconds >= 0.1f && seconds <= 0.5f);
	timeouts++;
	return kAXErrorSuccess;
}

static AXError
copy_extras(AXUIElementRef app, CFStringRef attr, CFTypeRef *bar)
{
	CHECK(!pthread_main_np() && app &&
	      CFEqual(attr, CFSTR("AXExtrasMenuBar")));
	probes++;
	*bar = AXUIElementCreateApplication(reported_owner);
	return kAXErrorSuccess;
}

static AXError
count_children(AXUIElementRef bar, CFStringRef attr, CFIndex *count)
{
	CHECK(bar && CFEqual(attr, kAXChildrenAttribute));
	*count = probes > empty_probes;
	return kAXErrorSuccess;
}

int
test_client(const char *path)
{
	CHECK(path && *path);
	return client;
}

#define mkd_status_client_image test_client
#define AXIsProcessTrusted() 1
#define AXUIElementSetMessagingTimeout set_timeout
#define AXUIElementCopyAttributeValue copy_extras
#define AXUIElementGetAttributeValueCount count_children
#define CGWindowListCopyWindowInfo(options, window) NULL
#include "../src/panel/status-discovery.c"

static int
finished(void *unused)
{
	(void)unused;
	return completed;
}

static int
probe(int accessory)
{
	completed = probes = timeouts = 0;
	mkd_status_probe_launch(getpid(), accessory, ^(int result) {
	  CHECK(pthread_main_np() && !completed);
	  completed = 1;
	  found = result;
	});
	CHECK(!completed && test_pump_runloop_until(finished, NULL, 3));
	CHECK(timeouts == 2 * probes);
	return found;
}

int
main(void)
{
	reported_owner = getpid();
	empty_probes = 1;
	CHECK(probe(1) && probes == 2);
	CHECK(!probe(0) && probes == 1);
	empty_probes = 0;
	CHECK(probe(0) && probes == 1);
	reported_owner = getppid();
	CHECK(!probe(0) && probes == 1);
	client = 1;
	CHECK(probe(0) && probes == 1);
	puts("PASS: async tray discovery, late scene items and owner "
	     "identity");
	return 0;
}
