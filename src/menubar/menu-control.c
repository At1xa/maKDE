#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "menu-control.h"
#include "control-name.h"

void *objc_autoreleasePoolPush(void);
void objc_autoreleasePoolPop(void *pool);

static CFDataRef
receive(CFMessagePortRef port, SInt32 message, CFDataRef data, void *info)
{
	const char *(*call)(const char *, const char *) = info;
	const char *reply = "ERROR: malformed menu command.\n", *bytes, *end;
	const char *separator;
	CFIndex length = data ? CFDataGetLength(data) : 0;
	CFDataRef result;
	void *pool;

	(void)port;
	(void)message;
	pool = objc_autoreleasePoolPush();
	if (length >= 2) {
		bytes = (const char *)CFDataGetBytePtr(data);
		end = bytes + length;
		separator = memchr(bytes, 0, (size_t)length);
		if (separator && separator < end - 1 && memchr(separator + 1, 0,
		    (size_t)(end - separator - 1)) == end - 1)
			reply = call(bytes, separator + 1);
	}
	if (!reply)
		reply = "ERROR: menu runtime returned no reply.\n";
	result = CFDataCreate(NULL, (const UInt8 *)reply, (CFIndex)strlen(reply));
	objc_autoreleasePoolPop(pool);
	return result;
}

CFMessagePortRef
mak4_menu_control_listen(const void *image,
    const char *(*call)(const char *, const char *))
{
	CFMessagePortContext context = {0, (void *)call, NULL, NULL, NULL};
	CFMessagePortRef port;
	CFRunLoopSourceRef source;
	CFStringRef name;
	Dl_info info;

	if (!dladdr(image, &info) || !info.dli_fname)
		return NULL;
	name = mak4_control_name(info.dli_fname, (int)getpid());
	if (!name)
		return NULL;
	port = CFMessagePortCreateLocal(NULL, name, receive, &context, NULL);
	CFRelease(name);
	/* The controller retains the native API path for restricted owners. */
	if (!port)
		return NULL;
	source = CFMessagePortCreateRunLoopSource(NULL, port, 0);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	CFRelease(source);
	return port;
}
