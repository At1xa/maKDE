#include <limits.h>
#include <stdint.h>
#include <string.h>

#include "call.h"

CFMessagePortRef
mak4_dock_port(const char *name)
{
	CFStringRef string;
	CFMessagePortRef port;

	string = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
	if (!string)
		return NULL;
	port = CFMessagePortCreateRemote(NULL, string);
	CFRelease(string);
	return port;
}

int
mak4_dock_send(CFMessagePortRef port, int argc, char *const *argv, FILE *out)
{
	CFMutableDataRef request;
	CFDataRef reply = NULL;
	const UInt8 *bytes;
	UInt8 *next;
	size_t length = 0, n;
	CFIndex count;
	SInt32 result;
	CFTimeInterval timeout;
	int i, status;

	for (i = 0; i < argc; i++) {
		n = strlen(argv[i]);
		if (n >= LONG_MAX || length > (size_t)LONG_MAX - n - 1)
			return 1;
		length += n + 1;
	}
	if (!(request = CFDataCreateMutable(NULL, (CFIndex)length)))
		return 1;
	CFDataSetLength(request, (CFIndex)length);
	next = CFDataGetMutableBytePtr(request);
	for (i = 0; i < argc; i++) {
		n = strlen(argv[i]) + 1;
		memcpy(next, argv[i], n);
		next += n;
	}
	/* Commands can render on the owner's main thread; keep liveness checks short. */
	timeout = (argc == 1 && (!strcmp(argv[0], "ping") ||
	    !strcmp(argv[0], "release"))) ? 3 : 60;
	result = CFMessagePortSendRequest(port, 0, request, 5, timeout,
	    kCFRunLoopDefaultMode, &reply);
	CFRelease(request);
	if (result != kCFMessagePortSuccess || !reply ||
	    CFDataGetLength(reply) < 1) {
		if (out)
			fprintf(stderr, "dock-call: no reply from runtime "
			    "(%d)\n", result);
		if (reply)
			CFRelease(reply);
		return result == kCFMessagePortIsInvalid ? 3 : 1;
	}
	bytes = CFDataGetBytePtr(reply);
	count = CFDataGetLength(reply) - 1;
	status = bytes[0] ? 1 : 0;
	if (out && (fwrite(bytes + 1, 1, (size_t)count, out) !=
	    (size_t)count || fflush(out) == EOF))
		status = 1;
	CFRelease(reply);
	return status;
}
