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

CFDataRef
mak4_minimize_targets(void *value)
{
	id host = value, windows, screens, window, view, applet, buttons,
	   items;
	id button, record, pids, pid, identity, key;
	CFMutableDataRef data;
	struct Mak4MinimizeTarget target;
	Ivar ivar;
	int (*psnforpid)(int, void *);
	unsigned long i, j, k, n;
	double top;

	data = CFDataCreateMutable(NULL, 0);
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
			identity = get(button, "identity");
			record = nil;
			for (k = 0; k < count(items); k++) {
				key = object(item(items, k),
				             "objectForKey:", (id)CFSTR("id"));
				if (key && identity &&
				    CFEqual(key, identity)) {
					record = item(items, k);
					break;
				}
			}
			pids =
			    object(record, "objectForKey:", (id)CFSTR("pids"));
			target.icon =
			    ((CGRect (*)(id, SEL, CGRect, id))objc_msgSend)(
			        button,
			        sel_registerName("convertRect:toView:"),
			        rect(button, "iconRect"), nil);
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
				if (!psnforpid(
				        ((int (*)(id, SEL))objc_msgSend)(
				            pid, sel_registerName("intValue")),
				        target.psn))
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
}

void
mak4_minimize_publish(void *host)
{
	CFDataRef data;

	if (!remote || !CFMessagePortIsValid(remote)) {
		mak4_minimize_publish_stop();
		remote = CFMessagePortCreateRemote(
		    NULL, CFSTR("org.mak4.panel.minimize"));
	}
	if (!remote || !(data = mak4_minimize_targets(host)))
		return;
	if ((!published || !CFEqual(published, data)) &&
	    CFMessagePortSendRequest(remote, 0, data, 0, 0, NULL, NULL) ==
	        kCFMessagePortSuccess) {
		if (published)
			CFRelease(published);
		published = CFRetain(data);
	}
	CFRelease(data);
}
