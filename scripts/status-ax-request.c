#include <ApplicationServices/ApplicationServices.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

int
main(int argc, char **argv)
{
	AXUIElementRef app;
	CFTypeRef children = NULL;
	AXError error;
	char *end;
	long pid;

	if (argc != 2)
		goto usage;
	errno = 0;
	pid = strtol(argv[1], &end, 10);
	if (errno || !*argv[1] || *end || pid <= 0 || pid > INT_MAX)
		goto usage;
	if (!AXIsProcessTrusted()) {
		fputs("status-ax-request: requester is not trusted\n", stderr);
		return 1;
	}
	app = AXUIElementCreateApplication((pid_t)pid);
	if (!app)
		return 1;
	AXUIElementSetMessagingTimeout(app, 2);
	error = AXUIElementCopyAttributeValue(app, kAXChildrenAttribute,
	    &children);
	if (children)
		CFRelease(children);
	CFRelease(app);
	if (error != kAXErrorSuccess && error != kAXErrorNoValue) {
		fprintf(stderr, "status-ax-request: AX request failed: %d\n",
		    error);
		return 1;
	}
	return 0;
usage:
	fputs("usage: status-ax-request PID\n", stderr);
	return 2;
}
