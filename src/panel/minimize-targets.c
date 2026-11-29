#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <string.h>

#include "../dock/minimize-target.h"
#include "../objc.h"
#include "minimize-targets.h"

static int (*psnforpid)(int, void *);

static int
validrect(CGRect r)
{
	return isfinite(r.origin.x) && isfinite(r.origin.y) &&
	       isfinite(CGRectGetMaxX(r)) && isfinite(CGRectGetMaxY(r)) &&
	       r.size.width > 0 && r.size.height > 0;
}

static CGRect
icon_rect(id button)
{
	return MSG2(CGRect, button, "convertRect:toView:", CGRect,
	            MSG(CGRect, button, "iconRect"), id, nil);
}

static double
overlap_area(CGRect bounds, CGRect screen)
{
	CGRect overlap;

	if (!validrect(bounds))
		return 0.0;
	overlap = CGRectIntersection(bounds, screen);
	return CGRectIsNull(overlap) ?
	               0.0 :
	               overlap.size.width * overlap.size.height;
}

static CGRect
clamp_rect(CGRect r, CGRect bounds)
{
	if (r.size.width > bounds.size.width)
		r.size.width = bounds.size.width;
	if (r.size.height > bounds.size.height)
		r.size.height = bounds.size.height;
	if (r.origin.x < CGRectGetMinX(bounds))
		r.origin.x = CGRectGetMinX(bounds);
	else if (CGRectGetMaxX(r) > CGRectGetMaxX(bounds))
		r.origin.x = CGRectGetMaxX(bounds) - r.size.width;
	if (r.origin.y < CGRectGetMinY(bounds))
		r.origin.y = CGRectGetMinY(bounds);
	else if (CGRectGetMaxY(r) > CGRectGetMaxY(bounds))
		r.origin.y = CGRectGetMaxY(bounds) - r.size.height;
	return r;
}

static CGPoint
revealed_offset(id window, id background, unsigned long index)
{
	Class wcls = object_getClass(window);
	CGRect wframe, bframe;

	if (!background ||
	    !class_respondsToSelector(wcls, sel_registerName("isVisible")) ||
	    MSG(unsigned char, window, "isVisible") ||
	    !class_respondsToSelector(object_getClass(background),
	                              sel_registerName("baseFrameAtIndex:")))
		return CGPointZero;
	wframe = MSG(CGRect, window, "frame");
	bframe = MSG1(CGRect, background, "baseFrameAtIndex:", unsigned long,
	              index);
	if (!validrect(bframe))
		return CGPointZero;
	return CGPointMake(bframe.origin.x - wframe.origin.x,
	                   bframe.origin.y - wframe.origin.y);
}

static void
scan_window(id host, id window, unsigned long index, id background, double top,
            const struct Mak4MinimizeQuery *query, CFMutableDataRef out,
            struct Mak4MinimizeTarget *best, double *best_area, int *matched)
{
	id applet, items, buttons, item, pids;
	CGRect frame, screen;
	CGPoint offset;
	struct Mak4MinimizeTarget target;
	unsigned long j, m, k, nitems, nbuttons, npids;
	double area;
	int pid;

	if (!MSG(unsigned char, window, "isOnActiveSpace"))
		return;
	screen = MSG(CGRect, MSG(id, window, "screen"), "frame");
	offset = revealed_offset(window, background, index);
	applet = MSG(id, MSG1(id, host, "viewIn:", id, window), "taskApplet");
	MSG(void, applet, "layoutSubtreeIfNeeded");
	items = MSG(id, applet, "items");
	buttons = MSG(id, applet, "taskButtons");
	nitems = mak4_count(items);
	nbuttons = mak4_count(buttons);
	for (j = 0, m = 0; j < nbuttons && m < nitems; j++, m++) {
		item = mak4_at(items, m);
		while (m < nitems && MSG1(unsigned char,
		                          MSG1(id, item, "objectForKey:", id,
		                               (id)CFSTR("role")),
		                          "isEqual:", id, (id)CFSTR("spacer")))
			if (++m < nitems)
				item = mak4_at(items, m);
		if (m >= nitems)
			break;
		frame = icon_rect(mak4_at(buttons, j));
		target.icon = MSG1(CGRect, window,
		                   "convertRectToScreen:", CGRect, frame);
		target.icon.origin.x += offset.x;
		target.icon.origin.y += offset.y;
		target.icon.origin.y = top - CGRectGetMaxY(target.icon);
		target.screen = screen;
		target.screen.origin.y = top - CGRectGetMaxY(screen);
		target.icon = clamp_rect(target.icon, target.screen);
		if (!validrect(target.icon) || !validrect(target.screen))
			continue;
		pids = MSG1(id, item, "objectForKey:", id, (id)CFSTR("pids"));
		npids = mak4_count(pids);
		for (k = 0; k < npids; k++) {
			pid = MSG(int, mak4_at(pids, k), "intValue");
			if (psnforpid(pid, target.psn))
				continue;
			if (!query) {
				CFDataAppendBytes(out, (const UInt8 *)&target,
				                  sizeof(target));
				continue;
			}
			if (memcmp(target.psn, query->psn, sizeof(target.psn)))
				continue;
			area = overlap_area(query->bounds, target.screen);
			if (area > *best_area) {
				*best_area = area;
				*best = target;
				*matched = 1;
			}
		}
	}
}

static void
scan(void *value, const struct Mak4MinimizeQuery *query, CFMutableDataRef out)
{
	id host = value, windows, screens, background = nil;
	Ivar ivar, bg_ivar;
	unsigned long i, nwindows;
	double top, best_area = -1.0;
	struct Mak4MinimizeTarget best;
	int matched = 0;

	if (!value || !out)
		return;
	if (!psnforpid)
		psnforpid = dlsym(RTLD_DEFAULT, "GetProcessForPID");
	screens = MSG(id, CLS("NSScreen"), "screens");
	if (!psnforpid || !mak4_count(screens))
		return;
	if (!(ivar = class_getInstanceVariable(object_getClass(host),
	                                       "_windows")))
		return;
	bg_ivar = class_getInstanceVariable(object_getClass(host),
	                                    "_background");
	if (bg_ivar)
		background = object_getIvar(host, bg_ivar);
	top = CGRectGetMaxY(MSG(CGRect, mak4_at(screens, 0), "frame"));
	windows = object_getIvar(host, ivar);
	nwindows = mak4_count(windows);
	memset(&best, 0, sizeof(best));
	for (i = 0; i < nwindows; i++)
		scan_window(host, mak4_at(windows, i), i, background, top,
		            query, out, &best, &best_area, &matched);
	if (query && matched)
		CFDataAppendBytes(out, (const UInt8 *)&best, sizeof(best));
}

CFDataRef
mak4_minimize_targets(void *value)
{
	CFMutableDataRef data = CFDataCreateMutable(NULL, 0);

	if (data)
		scan(value, NULL, data);
	return data;
}

CFDataRef
mak4_minimize_targets_query(void *value, CFDataRef request)
{
	CFMutableDataRef data;
	struct Mak4MinimizeQuery query;

	if (!request || !CFDataGetLength(request))
		return mak4_minimize_targets(value);
	data = CFDataCreateMutable(NULL, 0);
	if (data && CFDataGetLength(request) == (CFIndex)sizeof(query)) {
		memcpy(&query, CFDataGetBytePtr(request), sizeof(query));
		scan(value, &query, data);
	}
	return data;
}
