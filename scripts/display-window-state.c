#include <ApplicationServices/ApplicationServices.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "display-window-state.h"

struct saved_window {
	AXUIElementRef element;
	CGPoint position;
	CGSize size;
};
struct display_windows {
	struct saved_window *items;
	size_t count;
};

static int
frame(AXUIElementRef element, CGPoint *position, CGSize *size)
{
	CFTypeRef point = NULL, extent = NULL;
	int valid;

	AXUIElementCopyAttributeValue(element, kAXPositionAttribute, &point);
	AXUIElementCopyAttributeValue(element, kAXSizeAttribute, &extent);
	valid = point && extent && CFGetTypeID(point) == AXValueGetTypeID() &&
	    CFGetTypeID(extent) == AXValueGetTypeID() &&
	    AXValueGetValue(point, kAXValueCGPointType, position) &&
	    AXValueGetValue(extent, kAXValueCGSizeType, size);
	if (point)
		CFRelease(point);
	if (extent)
		CFRelease(extent);
	return valid;
}

static int
same(CGPoint a, CGSize b, CGPoint c, CGSize d)
{
	return fabs(a.x - c.x) < 1 && fabs(a.y - c.y) < 1 &&
	    fabs(b.width - d.width) < 1 && fabs(b.height - d.height) < 1;
}

static AXUIElementRef
find(pid_t pid, CGRect bounds)
{
	AXUIElementRef app, result = NULL;
	CFTypeRef windows = NULL;
	AXUIElementRef element;
	CGPoint position;
	CGSize size;
	CFIndex i;

	app = AXUIElementCreateApplication(pid);
	if (!app)
		return NULL;
	AXUIElementSetMessagingTimeout(app, 0.5);
	AXUIElementCopyAttributeValue(app, kAXWindowsAttribute, &windows);
	if (windows && CFGetTypeID(windows) == CFArrayGetTypeID()) {
		for (i = 0; i < CFArrayGetCount(windows); i++) {
			element = (AXUIElementRef)
			    CFArrayGetValueAtIndex(windows, i);
			if (frame(element, &position, &size) &&
			    same(position, size, bounds.origin, bounds.size)) {
				result = (AXUIElementRef)CFRetain(element);
				break;
			}
		}
	}
	if (windows)
		CFRelease(windows);
	CFRelease(app);
	return result;
}

struct display_windows *
display_windows_save(void)
{
	struct display_windows *saved;
	struct saved_window *item;
	CFArrayRef windows;
	CFDictionaryRef info;
	CFNumberRef value;
	CGRect bounds;
	CFIndex i;
	int pid, layer;
	double alpha;
	Boolean movable, sizable;

	if (!AXIsProcessTrusted()) {
		fputs("display probe requires accessibility access\n", stderr);
		return NULL;
	}
	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll |
	    kCGWindowListExcludeDesktopElements, kCGNullWindowID);
	if (!windows)
		return NULL;
	saved = calloc(1, sizeof(*saved));
	if (!saved) {
		CFRelease(windows);
		return NULL;
	}
	saved->items = calloc((size_t)CFArrayGetCount(windows),
	    sizeof(*saved->items));
	if (!saved->items)
		goto fail;
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		info = CFArrayGetValueAtIndex(windows, i);
		value = CFDictionaryGetValue(info, kCGWindowLayer);
		if (!value ||
		    !CFNumberGetValue(value, kCFNumberIntType, &layer) ||
		    layer != 0)
			continue;
		value = CFDictionaryGetValue(info, kCGWindowAlpha);
		if (value &&
		    CFNumberGetValue(value, kCFNumberDoubleType, &alpha) &&
		    alpha <= 0)
			continue;
		value = CFDictionaryGetValue(info, kCGWindowOwnerPID);
		if (!value ||
		    !CFNumberGetValue(value, kCFNumberIntType, &pid) ||
		    !CGRectMakeWithDictionaryRepresentation(
		    CFDictionaryGetValue(info, kCGWindowBounds), &bounds))
			goto fail;
		item = &saved->items[saved->count];
		item->element = find(pid, bounds);
		if (!item->element) {
			if (CFDictionaryGetValue(info, kCGWindowIsOnscreen) !=
			    kCFBooleanTrue)
				continue;
			fprintf(stderr, "cannot preserve window of PID %d\n",
			    pid);
			goto fail;
		}
		saved->count++;
		if (!frame(item->element, &item->position, &item->size) ||
		    AXUIElementIsAttributeSettable(item->element,
		    kAXPositionAttribute, &movable) || !movable ||
		    AXUIElementIsAttributeSettable(item->element,
		    kAXSizeAttribute, &sizable) || !sizable) {
			fprintf(stderr, "cannot restore window of PID %d\n",
			    pid);
			goto fail;
		}
	}
	CFRelease(windows);
	printf("saved %zu application window frames\n", saved->count);
	return saved;
fail:
	CFRelease(windows);
	display_windows_free(saved);
	return NULL;
}

int
display_windows_restore(struct display_windows *windows)
{
	struct saved_window *item;
	CGPoint position;
	CGSize size;
	AXValueRef point, extent;
	size_t i;
	int failed = 0;
	size_t changed = 0;

	for (i = 0; i < windows->count; i++) {
		item = &windows->items[i];
		if (frame(item->element, &position, &size) &&
		    same(position, size, item->position, item->size))
			continue;
		changed++;
		point = AXValueCreate(kAXValueCGPointType, &item->position);
		extent = AXValueCreate(kAXValueCGSizeType, &item->size);
		if (!point || !extent) {
			failed = 1;
		} else {
			AXUIElementSetAttributeValue(item->element,
			    kAXSizeAttribute,
			    extent);
			AXUIElementSetAttributeValue(item->element,
			    kAXPositionAttribute, point);
			if (!frame(item->element, &position, &size) ||
			    !same(position, size, item->position,
			    item->size)) {
				fprintf(stderr, "restore failed: window %zu\n",
				    i);
				failed = 1;
			}
		}
		if (point)
			CFRelease(point);
		if (extent)
			CFRelease(extent);
	}
	printf("window frames verified=%zu restored=%zu failed=%d\n",
	    windows->count, changed, failed);
	return !failed;
}

void
display_windows_free(struct display_windows *windows)
{
	size_t i;

	if (!windows)
		return;
	for (i = 0; i < windows->count; i++)
		CFRelease(windows->items[i].element);
	free(windows->items);
	free(windows);
}
