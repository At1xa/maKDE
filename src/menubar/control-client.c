#include <CoreFoundation/CoreFoundation.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "control-client.h"

int
mak4_control_send(const char *endpoint, const char *command,
    const char *argument, CFDataRef *reply)
{
	CFStringRef name;
	CFMessagePortRef port;
	CFDataRef request;
	size_t a, b, length;
	char *bytes;
	SInt32 result;

	*reply = NULL;
	name = CFStringCreateWithCString(NULL, endpoint,
	    kCFStringEncodingUTF8);
	if (!name)
		return kCFMessagePortTransportError;
	port = CFMessagePortCreateRemote(NULL, name);
	CFRelease(name);
	if (!port)
		return 0;
	a = strlen(command);
	b = strlen(argument);
	if (b > SIZE_MAX - 2 || a > SIZE_MAX - b - 2 ||
	    a + b + 2 > LONG_MAX) {
		CFRelease(port);
		return kCFMessagePortTransportError;
	}
	length = a + b + 2;
	bytes = malloc(length);
	if (!bytes) {
		CFRelease(port);
		return kCFMessagePortTransportError;
	}
	memcpy(bytes, command, a + 1);
	memcpy(bytes + a + 1, argument, b + 1);
	request = CFDataCreate(NULL, (const UInt8 *)bytes, (CFIndex)length);
	free(bytes);
	if (!request) {
		CFRelease(port);
		return kCFMessagePortTransportError;
	}
	result = CFMessagePortSendRequest(port, 0, request, 5, 15,
	    kCFRunLoopDefaultMode, reply);
	CFRelease(request);
	CFRelease(port);
	if (result != kCFMessagePortSuccess || !*reply) {
		if (*reply)
			CFRelease(*reply);
		*reply = NULL;
		return result ? result : kCFMessagePortTransportError;
	}
	return 1;
}
