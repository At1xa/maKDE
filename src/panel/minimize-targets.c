#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../dock/minimize-target.h"
#include "minimize-targets.h"

static CFMessagePortRef remote;
static CFDataRef published;
static uint64_t published_geometry;
static int geometry_valid;
static int (*psnforpid)(int, void *);

static id
get(id receiver, const char *name)
{
	return ((id (*)(id, SEL))objc_msgSend)(receiver,
	                                       sel_registerName(name));
}

static id
object(id receiver, const char *name, id value)
{
	return ((id (*)(id, SEL, id))objc_msgSend)(
	    receiver, sel_registerName(name), value);
}

static CGRect
rect(id receiver, const char *name)
{
	return ((CGRect (*)(id, SEL))objc_msgSend)(receiver,
	                                           sel_registerName(name));
}

static id
item(id receiver, unsigned long index)
{
	return ((id (*)(id, SEL, unsigned long))objc_msgSend)(
	    receiver, sel_registerName("objectAtIndex:"), index);
}

static unsigned long
count(id receiver)
{
	return ((unsigned long (*)(id, SEL))objc_msgSend)(
	    receiver, sel_registerName("count"));
}

static CGRect
icon_rect(id button)
{
	return ((CGRect (*)(id, SEL, CGRect, id))objc_msgSend)(button,
	    sel_registerName("convertRect:toView:"),
	    rect(button, "iconRect"), nil);
}

static int
integer(id value)
{
	return ((int (*)(id, SEL))objc_msgSend)(value,
	    sel_registerName("intValue"));
}

static uint64_t
hash(uint64_t value, const void *bytes, size_t size)
{
	const unsigned char *p = bytes;
	size_t i;

	for (i = 0; i < size; i++) {
		value ^= p[i];
		value *= UINT64_C(1099511628211);
	}
	return value;
}

static uint64_t
geometry(void *value)
{
	id host = value, windows, window, applet, buttons, button, items, pids;
	Ivar ivar;
	CGRect frame;
	unsigned long i, j, k;
	int pid;
	uint64_t result = UINT64_C(14695981039346656037);

	ivar = class_getInstanceVariable(object_getClass(host), "_windows");
	if (!ivar)
		return result;
	windows = object_getIvar(host, ivar);
	for (i = 0; i < count(windows); i++) {
		window = item(windows, i);
		if (!((unsigned char (*)(id, SEL))objc_msgSend)(window,
		    sel_registerName("isOnActiveSpace")))
			continue;
		result = hash(result, &window, sizeof(window));
		frame = rect(window, "frame");
		result = hash(result, &frame, sizeof(frame));
		frame = rect(get(window, "screen"), "frame");
		result = hash(result, &frame, sizeof(frame));
		applet = get(object(host, "viewIn:", window),
		    "taskApplet");
		items = get(applet, "items");
		buttons = get(applet, "taskButtons");
		for (j = 0; j < count(buttons); j++) {
			button = item(buttons, j);
			frame = icon_rect(button);
			result = hash(result, &frame, sizeof(frame));
			pids = object(item(items, j), "objectForKey:",
			    (id)CFSTR("pids"));
			k = count(pids);
			result = hash(result, &k, sizeof(k));
			for (k = 0; k < count(pids); k++) {
				pid = integer(item(pids, k));
				result = hash(result, &pid, sizeof(pid));
			}
		}
	}
	return result;
}

CFDataRef
mak4_minimize_targets(void *value)
{
	id host = value, windows, screens, window, view, applet, buttons,
	   items;
	id button, record, pids, pid;
	CFMutableDataRef data;
	struct Mak4MinimizeTarget target;
	Ivar ivar;
	unsigned long i, j, n;
	double top;

	data = CFDataCreateMutable(NULL, 0);
	if (!psnforpid)
		psnforpid = dlsym(RTLD_DEFAULT, "GetProcessForPID");
	ivar = class_getInstanceVariable(object_getClass(host), "_windows");
	screens = get((id)objc_getClass("NSScreen"), "screens");
	if (!data || !psnforpid || !ivar || !count(screens))
		return data;
	top = CGRectGetMaxY(rect(item(screens, 0), "frame"));
	windows = object_getIvar(host, ivar);
	for (i = 0; i < count(windows); i++) {
		window = item(windows, i);
		if (!((unsigned char (*)(id, SEL))objc_msgSend)(
		        window, sel_registerName("isOnActiveSpace")))
			continue;
		view = object(host, "viewIn:", window);
		applet = get(view, "taskApplet");
		((void (*)(id, SEL))objc_msgSend)(
		    applet, sel_registerName("layoutSubtreeIfNeeded"));
		buttons = get(applet, "taskButtons");
		items = get(applet, "items");
		for (j = 0; j < count(buttons); j++) {
			button = item(buttons, j);
			/* Buttons preserve model order. */
			record = item(items, j);
			pids =
			    object(record, "objectForKey:", (id)CFSTR("pids"));
			target.icon = icon_rect(button);
			target.icon =
			    ((CGRect (*)(id, SEL, CGRect))objc_msgSend)(
			        window,
			        sel_registerName("convertRectToScreen:"),
			        target.icon);
			target.icon.origin.y =
			    top - CGRectGetMaxY(target.icon);
			target.screen = rect(get(window, "screen"), "frame");
			target.screen.origin.y =
			    top - CGRectGetMaxY(target.screen);
			if (CGRectIsEmpty(target.icon))
				continue;
			for (n = 0; n < count(pids); n++) {
				pid = item(pids, n);
				if (!psnforpid(integer(pid), target.psn))
					CFDataAppendBytes(
					    data, (const UInt8 *)&target,
					    sizeof(target));
			}
		}
	}
	return data;
}

void
mak4_minimize_publish_stop(void)
{
	if (remote)
		CFRelease(remote);
	if (published)
		CFRelease(published);
	remote = NULL;
	published = NULL;
	geometry_valid = 0;
}

void
mak4_minimize_publish(void *host)
{
	CFDataRef data;
	uint64_t current;

	if (!remote || !CFMessagePortIsValid(remote)) {
		mak4_minimize_publish_stop();
		remote = CFMessagePortCreateRemote(
		    NULL, CFSTR("org.mak4.panel.minimize"));
	}
	if (!remote)
		return;
	current = geometry(host);
	if (geometry_valid && current == published_geometry)
		return;
	if (!(data = mak4_minimize_targets(host)))
		return;
	if (published && CFEqual(published, data)) {
		published_geometry = current;
		geometry_valid = 1;
	} else if (CFMessagePortSendRequest(remote, 0, data, 0, 0,
	    NULL, NULL) == kCFMessagePortSuccess) {
		if (published)
			CFRelease(published);
		published = CFRetain(data);
		published_geometry = current;
		geometry_valid = 1;
	}
	CFRelease(data);
}
