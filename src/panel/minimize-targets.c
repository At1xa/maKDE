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
	for (size_t i = 0; i < size; i++) {
		value ^= p[i];
		value *= UINT64_C(1099511628211);
	}
	return value;
}

static uint64_t
scan(void *value, CFMutableDataRef output)
{
	id host = value, windows, window, applet, buttons, items, pids, screens;
	Ivar ivar;
	CGRect frame, screen;
	struct Mak4MinimizeTarget target;
	unsigned long i, j, k, m, count;
	int pid;
	double top = 0;
	uint64_t result = UINT64_C(14695981039346656037);

	if (output) {
		if (!psnforpid) psnforpid = dlsym(RTLD_DEFAULT, "GetProcessForPID");
		screens = MSG(id, CLS("NSScreen"), "screens");
		if (!psnforpid || !mak4_count(screens)) return result;
		top = CGRectGetMaxY(MSG(CGRect, mak4_at(screens, 0), "frame"));
	}
	if (!(ivar = class_getInstanceVariable(object_getClass(host), "_windows")))
		return result;
	windows = object_getIvar(host, ivar);
	for (i = 0; i < mak4_count(windows); i++) {
		window = mak4_at(windows, i);
		if (!MSG(BOOL, window, "isOnActiveSpace")) continue;
		screen = MSG(CGRect, MSG(id, window, "screen"), "frame");
		if (!output) {
			frame = MSG(CGRect, window, "frame");
			result = hash(hash(hash(result, &window, sizeof(window)),
			    &frame, sizeof(frame)), &screen, sizeof(screen));
		}
		applet = MSG(id, MSG1(id, host, "viewIn:", id, window), "taskApplet");
		if (output) MSG(void, applet, "layoutSubtreeIfNeeded");
		items = MSG(id, applet, "items");
		buttons = MSG(id, applet, "taskButtons");
		for (j = 0, m = 0; j < mak4_count(buttons) && m < mak4_count(items); j++, m++) {
			id item = mak4_at(items, m);
			while (m < mak4_count(items) &&
			    MSG1(BOOL, MSG1(id, item, "objectForKey:", id, (id)CFSTR("role")),
			         "isEqual:", id, (id)CFSTR("spacer"))) {
				if (++m < mak4_count(items))
					item = mak4_at(items, m);
			}
			if (m >= mak4_count(items)) break;
			frame = icon_rect(mak4_at(buttons, j));
			if (output) {
				target.icon = MSG1(CGRect, window, "convertRectToScreen:", CGRect, frame);
				target.icon.origin.y = top - CGRectGetMaxY(target.icon);
				target.screen = screen;
				target.screen.origin.y = top - CGRectGetMaxY(screen);
				if (CGRectIsEmpty(target.icon)) continue;
			} else {
				result = hash(result, &frame, sizeof(frame));
			}
			pids = MSG1(id, item, "objectForKey:", id, (id)CFSTR("pids"));
			count = mak4_count(pids);
			if (!output) result = hash(result, &count, sizeof(count));
			for (k = 0; k < count; k++) {
				pid = MSG(int, mak4_at(pids, k), "intValue");
				if (!output) result = hash(result, &pid, sizeof(pid));
				else if (!psnforpid(pid, target.psn))
					CFDataAppendBytes(output, (const UInt8 *)&target, sizeof(target));
			}
		}
	}
	return result;
}

CFDataRef
mak4_minimize_targets(void *value)
{
	CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
	if (data) scan(value, data);
	return data;
}

void
mak4_minimize_publish_stop(void)
{
	if (remote) CFRelease(remote);
	if (published) CFRelease(published);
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
		remote = CFMessagePortCreateRemote(NULL, CFSTR("org.mak4.panel.minimize"));
	}
	if (!remote) return;
	current = scan(host, NULL);
	if (geometry_valid && current == published_geometry) return;
	if (!(data = mak4_minimize_targets(host))) return;
	if (published && CFEqual(published, data)) {
		published_geometry = current;
		geometry_valid = 1;
	} else if (CFMessagePortSendRequest(remote, 0, data, 0, 0, NULL, NULL) ==
	    kCFMessagePortSuccess) {
		if (published) CFRelease(published);
		published = CFRetain(data);
		published_geometry = current;
		geometry_valid = 1;
	}
	CFRelease(data);
}
