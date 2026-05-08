#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdlib.h>
#include <string.h>

#include "../objc.h"
#include "command-reply.h"

const char *
mak4_command_reply(const char *name, const char *text)
{
	CFMutableDictionaryRef replies;
	CFStringRef key;
	CFDataRef data;

	key = CFStringCreateWithFormat(NULL, NULL, CFSTR("org.mak4.reply.%s"),
	    name);
	data = CFDataCreate(NULL, (const UInt8 *)text, (CFIndex)strlen(text) + 1);
	if (!key || !data)
		abort();
	/* Foundation owns the bytes across pool drains and runtime replacement. */
	replies = (CFMutableDictionaryRef)MSG(id, MSG(id, CLS("NSThread"),
	    "currentThread"), "threadDictionary");
	CFDictionarySetValue(replies, key, data);
	CFRelease(key);
	CFRelease(data);
	return (const char *)CFDataGetBytePtr(data);
}
