#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../dock/minimize-target.h"
#include "../objc.h"
#include "minimize-targets.h"

static CFMessagePortRef remote;
static CFDataRef published;
static uint64_t published_geometry;
static int geometry_valid;
static int (*psnforpid)(int, void *);

static CGRect
icon_rect(id button)
{
	return MSG2(CGRect, button, "convertRect:toView:", CGRect,
	    MSG(CGRect, button, "iconRect"), id, nil);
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
	for (i = 0; i < mak4_count(windows); i++) {
		window = mak4_at(windows, i);
		if (!MSG(BOOL, window, "isOnActiveSpace"))
			continue;
		result = hash(result, &window, sizeof(window));
		frame = MSG(CGRect, window, "frame");
		result = hash(result, &frame, sizeof(frame));
		frame = MSG(CGRect, MSG(id, window, "screen"), "frame");
		result = hash(result, &frame, sizeof(frame));
		applet = MSG(id, MSG1(id, host, "viewIn:", id, window),
		    "taskApplet");
		items = MSG(id, applet, "items");
		buttons = MSG(id, applet, "taskButtons");
		for (j = 0; j < mak4_count(buttons); j++) {
			button = mak4_at(buttons, j);
			frame = icon_rect(button);
			result = hash(result, &frame, sizeof(frame));
			pids = MSG1(id, mak4_at(items, j), "objectForKey:",
			    id, (id)CFSTR("pids"));
			k = mak4_count(pids);
			result = hash(result, &k, sizeof(k));
			for (k = 0; k < mak4_count(pids); k++) {
				pid = MSG(int, mak4_at(pids, k), "intValue");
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
	screens = MSG(id, CLS("NSScreen"), "screens");
	if (!data || !psnforpid || !ivar || !mak4_count(screens))
		return data;
	top = CGRectGetMaxY(MSG(CGRect, mak4_at(screens, 0), "frame"));
	windows = object_getIvar(host, ivar);
	for (i = 0; i < mak4_count(windows); i++) {
		window = mak4_at(windows, i);
		if (!MSG(BOOL, window, "isOnActiveSpace"))
			continue;
		view = MSG1(id, host, "viewIn:", id, window);
		applet = MSG(id, view, "taskApplet");
		MSG(void, applet, "layoutSubtreeIfNeeded");
		buttons = MSG(id, applet, "taskButtons");
		items = MSG(id, applet, "items");
		for (j = 0; j < mak4_count(buttons); j++) {
			button = mak4_at(buttons, j);
			/* Buttons preserve model order. */
			record = mak4_at(items, j);
			pids = MSG1(id, record, "objectForKey:", id, (id)CFSTR("pids"));
			target.icon = icon_rect(button);
			target.icon = MSG1(CGRect, window, "convertRectToScreen:",
			    CGRect, target.icon);
			target.icon.origin.y =
			    top - CGRectGetMaxY(target.icon);
			target.screen = MSG(CGRect, MSG(id, window, "screen"), "frame");
			target.screen.origin.y =
			    top - CGRectGetMaxY(target.screen);
			if (CGRectIsEmpty(target.icon))
				continue;
			for (n = 0; n < mak4_count(pids); n++) {
				pid = mak4_at(pids, n);
				if (!psnforpid(MSG(int, pid, "intValue"), target.psn))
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
