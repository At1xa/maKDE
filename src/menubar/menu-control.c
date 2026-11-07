#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "menu-control.h"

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
	const char *stem;
	size_t n;

	if (!dladdr(image, &info) || !info.dli_fname)
		return NULL;
	stem = strrchr(info.dli_fname, '/');
	stem = stem ? stem + 1 : info.dli_fname;
	n = strlen(stem);
	if (n > 6 && !strcmp(stem + n - 6, ".dylib"))
		n -= 6;
	name = CFStringCreateWithFormat(NULL, NULL, CFSTR("org.mak4.menu.%.*s.%d"),
	    (int)n, stem, (int)getpid());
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
