#ifndef MAK4_CONTROL_NAME_H
#define MAK4_CONTROL_NAME_H

#include <CoreFoundation/CoreFoundation.h>
#include <limits.h>
#include <string.h>


static inline CFStringRef
mak4_control_name(const char *path, int pid)
{
	const char *stem;
	CFStringRef text, name;
	size_t n;

	if (!path || pid <= 0)
		return NULL;
	stem = strrchr(path, '/');
	stem = stem ? stem + 1 : path;
	n = strlen(stem);
	if (n > 6 && !strcmp(stem + n - 6, ".dylib"))
		n -= 6;
	if (!n || n > INT_MAX)
		return NULL;
	text = CFStringCreateWithBytes(NULL, (const UInt8 *)stem, (CFIndex)n,
	    kCFStringEncodingUTF8, 0);
	if (!text)
		return NULL;
	name = CFStringCreateWithFormat(NULL, NULL,
	    CFSTR("org.mak4.menu.%@.%d"), text, pid);
	CFRelease(text);
	return name;
}

#endif
