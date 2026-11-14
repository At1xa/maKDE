#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-transport.h"

#define CHECK(e) do { if (!(e)) { \
	fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); exit(1); \
} } while (0)

static struct mak4_status_host *host;
static struct mak4_status_owner *owner;
static char name[128];
static int nested, received;
static double sent, latency;
static CFStringRef trackingmode;

static void
sendsecond(CFRunLoopTimerRef timer, void *info)
{
	(void)timer;
	(void)info;
	sent = CFAbsoluteTimeGetCurrent();
	CHECK(mak4_status_host_command(host, name, "switch", "") == 1);
}

int
main(void)
{
	char service[128], pixelsname[128];
	mach_port_t port, pixels;
	CFRunLoopTimerRef timer;
	CFRunLoopTimerContext context = {0};
	CFStringRef modes[] = {kCFRunLoopDefaultMode,
	    CFSTR("NSEventTrackingRunLoopMode"), CFSTR("NSModalPanelRunLoopMode")};
	unsigned i;

	snprintf(service, sizeof(service), "org.mak4.tracking.%d", getpid());
	snprintf(pixelsname, sizeof(pixelsname), "%s.pixels", service);
	snprintf(name, sizeof(name), "org.mak4.owner.%d", getpid());
	CHECK(mak4_status_pixels_listen(pixelsname, &pixels) == KERN_SUCCESS);
	host = mak4_status_host_start(service, pixels,
	    ^(pid_t pid, const char *n) { (void)pid; (void)n; },
	    ^(pid_t pid, const char *a, const char *b) {
		(void)pid; (void)a; (void)b;
	    });
	CHECK(host);
	CHECK(bootstrap_look_up(bootstrap_port, service, &port) == KERN_SUCCESS);
	owner = mak4_status_owner_bind(port, name,
	    ^(const char *command, const char *argument) {
		CFAbsoluteTime until;

		(void)argument;
		if (!strcmp(command, "switch")) {
			latency = CFAbsoluteTimeGetCurrent() - sent;
			received = nested ? 1 : 2;
			return;
		}
		CHECK(!strcmp(command, "track"));
		nested = 1;
		until = CFAbsoluteTimeGetCurrent() + .25;
		while (!received && CFAbsoluteTimeGetCurrent() < until)
			CFRunLoopRunInMode(trackingmode, .005, 0);
		nested = 0;
	    });
	CHECK(owner);
	mach_port_deallocate(mach_task_self(), port);
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, .02, 0);
	for (i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
		trackingmode = modes[i];
		received = 0;
		timer = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + .02,
		    0, 0, 0, sendsecond, &context);
		CFRunLoopAddTimer(CFRunLoopGetMain(), timer, trackingmode);
		CHECK(mak4_status_host_command(host, name, "track", "") == 1);
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .35, 0);
		printf("status switch latency %.3fms; delivered %s nested tracking\n",
		    latency * 1000, received == 1 ? "during" : "after");
		CFRunLoopTimerInvalidate(timer);
		CFRelease(timer);
		CHECK(received == 1 && latency < .1);
	}
	mak4_status_owner_stop(owner);
	mak4_status_host_stop(host);
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, .02, 0);
	mak4_status_pixels_close(pixels);
	return 0;
}
