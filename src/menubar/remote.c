#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../objc.h"
#include "remote.h"

/* NSUTF8StringEncoding. */
#define UTF8 4
#define TRAY 4
#define BOUNDS 6

static id
format(const char *text)
{
	return STR(text);
}

id
mak4_remote_channel(const char *name)
{
	const char *suffix = getenv("MAK4_PANEL_CHANNEL");
	CFStringRef channel;

	if (!suffix || !*suffix)
		return format(name);
	channel = CFStringCreateWithFormat(NULL, NULL, CFSTR("%s.%s"), name,
	    suffix);
	return channel ? MSG(id, (id)channel, "autorelease") : format(name);
}

id
mak4_remote_encode(id value)
{
	id data = MSG3(id, CLS("NSJSONSerialization"),
	    "dataWithJSONObject:options:error:", id, value, unsigned long, 0,
	    id *, NULL);

	if (!data)
		return 0;
	return MSG(id, MSG2(id, MSG(id, CLS("NSString"), "alloc"),
	    "initWithData:encoding:", id, data, unsigned long, UTF8),
	    "autorelease");
}

id
mak4_remote_decode(id text)
{
	id data;

	if (!text || !MSG1(BOOL, text, "isKindOfClass:", id, CLS("NSString")))
		return 0;
	data = MSG1(id, text, "dataUsingEncoding:", unsigned long, UTF8);
	return data ? MSG3(id, CLS("NSJSONSerialization"),
	    "JSONObjectWithData:options:error:", id, data, unsigned long, 0,
	    id *, NULL) : 0;
}

/* The host's answer to a message of kind, or nonzero when it took it. */
static int
send(int kind, id data)
{
	CFMessagePortRef host;
	SInt32 result;

	host = CFMessagePortCreateRemote(NULL,
	    (CFStringRef)mak4_remote_channel("org.mak4.panel.host"));
	if (!host)
		return 0;
	result = CFMessagePortSendRequest(host, kind, (CFDataRef)data, .01, 0,
	    NULL, NULL);
	CFRelease(host);
	return result == kCFMessagePortSuccess;
}

static void
post(const char *name, id object)
{
	MSG4(void, MSG(id, CLS("NSDistributedNotificationCenter"),
	    "defaultCenter"), "postNotificationName:object:userInfo:"
	    "deliverImmediately:", id, mak4_remote_channel(name), id, object, id,
	    0, BOOL, YES);
}

void
mak4_remote_publish(const char *kind, id message)
{
	id keys[2] = {STR("kind"), STR("message")}, values[2], body, data;

	values[0] = STR(kind);
	values[1] = message;
	body = MSG3(id, CLS("NSDictionary"), "dictionaryWithObjects:forKeys:"
	    "count:", id *, values, id *, keys, unsigned long, 2);
	data = MSG1(id, mak4_remote_encode(body), "dataUsingEncoding:",
	    unsigned long, UTF8);
	if (data && send(TRAY, data))
		return;
	post(!strcmp(kind, "tray") ? "org.mak4.panel.tray-surfaces" :
	    "org.mak4.panel.menu-surfaces", message);
}

void
mak4_remote_announce(id object)
{
	id data = MSG1(id, object, "dataUsingEncoding:", unsigned long, UTF8);

	if (data && send(BOUNDS, data))
		return;
	post("org.mak4.panel.menu", object);
}

uint32_t
mak4_remote_context(id window)
{
	SEL visible = sel_registerName("_setOcclusionStateIsVisible:");
	id view = MSG(id, window, "contentView"), context;

	MSG1(void, view, "setWantsLayer:", BOOL, YES);
	if (!MSG(BOOL, window, "isVisible"))
		MSG(void, window, "orderFrontRegardless");
	if (!MSG1(BOOL, window, "respondsToSelector:", SEL, visible))
		return 0;
	((void (*)(id, SEL, BOOL))objc_msgSend)(window, visible, YES);
	MSG(void, view, "displayIfNeeded");
	MSG(void, CLS("CATransaction"), "flush");
	context = MSG1(id, MSG(id, view, "layer"), "valueForKey:", id,
	    STR("context"));
	return MSG(unsigned int, MSG1(id, context, "valueForKey:", id,
	    STR("contextId")), "unsignedIntValue");
}

id
mak4_remote_own_port(void)
{
	Dl_info image;
	const char *stem;
	char *name;
	size_t n;
	CFStringRef port;

	if (!dladdr((void *)&mak4_remote_own_port, &image) || !image.dli_fname)
		return STR("");
	stem = strrchr(image.dli_fname, '/');
	stem = stem ? stem + 1 : image.dli_fname;
	if (!(name = strdup(stem)))
		return STR("");
	n = strlen(name);
	if (n > 6 && !strcmp(name + n - 6, ".dylib"))
		name[n - 6] = 0;
	port = CFStringCreateWithFormat(NULL, NULL, CFSTR("org.mak4.menu.%s.%d"),
	    name, (int)getpid());
	free(name);
	return port ? MSG(id, (id)port, "autorelease") : STR("");
}

int
mak4_remote_command(id name, const char *verb, id argument)
{
	CFMessagePortRef port;
	CFMutableDataRef bytes;
	const char *text;
	SInt32 result;

	if (!name || !MSG(unsigned long, name, "length"))
		return 0;
	if (!(port = CFMessagePortCreateRemote(NULL, (CFStringRef)name)))
		return 0;
	text = argument ? MSG(const char *, argument, "UTF8String") : "";
	bytes = CFDataCreateMutable(NULL, 0);
	CFDataAppendBytes(bytes, (const UInt8 *)verb, (CFIndex)strlen(verb) + 1);
	CFDataAppendBytes(bytes, (const UInt8 *)text, (CFIndex)strlen(text) + 1);
	result = CFMessagePortSendRequest(port, 0, bytes, 0, 0, NULL, NULL);
	CFRelease(bytes);
	CFRelease(port);
	return result == kCFMessagePortSuccess;
}
