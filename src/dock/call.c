#include <CoreFoundation/CoreFoundation.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int
call(int argc, char **argv)
{
	CFStringRef name;
	CFMessagePortRef port;
	CFMutableDataRef request;
	CFDataRef reply = NULL;
	const UInt8 *bytes;
	UInt8 *next;
	size_t length = 0, n;
	CFIndex count;
	SInt32 result;
	int i, status;

	name = CFStringCreateWithCString(NULL, argv[1], kCFStringEncodingUTF8);
	if (!name)
		return 1;
	port = CFMessagePortCreateRemote(NULL, name);
	CFRelease(name);
	if (!port)
		return 3;
	for (i = 2; i < argc; i++) {
		n = strlen(argv[i]);
		if (n >= LONG_MAX || length > (size_t)LONG_MAX - n - 1) {
			CFRelease(port);
			return 1;
		}
		length += n + 1;
	}
	request = CFDataCreateMutable(NULL, (CFIndex)length);
	if (!request) {
		CFRelease(port);
		return 1;
	}
	CFDataSetLength(request, (CFIndex)length);
	next = CFDataGetMutableBytePtr(request);
	for (i = 2; i < argc; i++) {
		n = strlen(argv[i]) + 1;
		memcpy(next, argv[i], n);
		next += n;
	}
	/* Commands can render on the owner's main thread. */
	result = CFMessagePortSendRequest(port, 0, request, 5, 60,
	    kCFRunLoopDefaultMode, &reply);
	CFRelease(request);
	CFRelease(port);
	if (result != kCFMessagePortSuccess || !reply ||
	    CFDataGetLength(reply) < 1) {
		fprintf(stderr, "dock-call: no reply from runtime (%d)\n",
		    result);
		if (reply)
			CFRelease(reply);
		return result == kCFMessagePortIsInvalid ? 3 : 1;
	}
	bytes = CFDataGetBytePtr(reply);
	count = CFDataGetLength(reply) - 1;
	status = bytes[0] ? 1 : 0;
	if (fwrite(bytes + 1, 1, (size_t)count, stdout) != (size_t)count ||
	    fflush(stdout) == EOF)
		status = 1;
	CFRelease(reply);
	return status;
}

int
main(int argc, char **argv)
{
	if (argc < 3) {
		fputs("usage: dock-call PORT ARG...\n", stderr);
		return 2;
	}
	return call(argc, argv);
}
