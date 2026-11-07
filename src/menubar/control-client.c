#include <CoreFoundation/CoreFoundation.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>

#include "control-client.h"
#include "control-name.h"

static int
send(CFStringRef name, const char *command,
    const char *argument, CFDataRef *reply)
{
	CFMessagePortRef port;
	CFMutableDataRef request;
	size_t a, b, length;
	UInt8 *bytes;
	SInt32 result;

	*reply = NULL;
	if (!name)
		return kCFMessagePortTransportError;
	port = CFMessagePortCreateRemote(NULL, name);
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
	request = CFDataCreateMutable(NULL, (CFIndex)length);
	if (!request) {
		CFRelease(port);
		return kCFMessagePortTransportError;
	}
	CFDataSetLength(request, (CFIndex)length);
	bytes = CFDataGetMutableBytePtr(request);
	memcpy(bytes, command, a + 1);
	memcpy(bytes + a + 1, argument, b + 1);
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

int
mak4_control_send(const char *endpoint, const char *command,
    const char *argument, CFDataRef *reply)
{
	CFStringRef name = CFStringCreateWithCString(NULL, endpoint,
	    kCFStringEncodingUTF8);
	int result = send(name, command, argument, reply);

	if (name)
		CFRelease(name);
	return result;
}

int
mak4_control_send_image(const char *path, int pid, const char *command,
    const char *argument, CFDataRef *reply)
{
	CFStringRef name = mak4_control_name(path, pid);
	int result = send(name, command, argument, reply);

	if (name)
		CFRelease(name);
	return result;
}
