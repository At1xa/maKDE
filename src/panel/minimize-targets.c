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

#define MID(o, s) MSG(id, (o), (s))
#define MV(o, s) MSG(void, (o), (s))

static int (*psnforpid)(int, void *);

static int
validrect(CGRect r)
{
	return isfinite(r.origin.x) && isfinite(r.origin.y) &&
	       isfinite(CGRectGetMaxX(r)) && isfinite(CGRectGetMaxY(r)) &&
	       r.size.width > 0 && r.size.height > 0;
}

static CGRect
clamp_rect(CGRect r, CGRect b)
{
	if (r.size.width > b.size.width)
		r.size.width = b.size.width;
	if (r.size.height > b.size.height)
		r.size.height = b.size.height;
	if (r.origin.x < CGRectGetMinX(b))
		r.origin.x = CGRectGetMinX(b);
	else if (CGRectGetMaxX(r) > CGRectGetMaxX(b))
		r.origin.x = CGRectGetMaxX(b) - r.size.width;
	if (r.origin.y < CGRectGetMinY(b))
		r.origin.y = CGRectGetMinY(b);
	else if (CGRectGetMaxY(r) > CGRectGetMaxY(b))
		r.origin.y = CGRectGetMaxY(b) - r.size.height;
	return r;
}

static CGPoint
rev_off(id w, id bg, unsigned long idx)
{
	CGRect wf, bf;

	if (!bg ||
	    !class_respondsToSelector(object_getClass(w),
	                              sel_registerName("isVisible")) ||
	    MSG(unsigned char, w, "isVisible") ||
	    !class_respondsToSelector(object_getClass(bg),
	                              sel_registerName("baseFrameAtIndex:")))
		return CGPointZero;
	wf = MSG(CGRect, w, "frame");
	bf = MSG1(CGRect, bg, "baseFrameAtIndex:", unsigned long, idx);
	return validrect(bf) ? CGPointMake(bf.origin.x - wf.origin.x,
	                                   bf.origin.y - wf.origin.y) :
	                       CGPointZero;
}

static void
scan_win(id host, id w, unsigned long idx, id bg, double top,
         const struct Mak4MinimizeQuery *q, CFMutableDataRef out,
         struct Mak4MinimizeTarget *best, double *barea, int *matched)
{
	id ap, its, btns, it, pids;
	CGRect f, scr, ov;
	CGPoint off;
	struct Mak4MinimizeTarget t;
	unsigned long j, m, k, ni, nb, np;
	double a;

	if (!MSG(unsigned char, w, "isOnActiveSpace"))
		return;
	scr = MSG(CGRect, MID(w, "screen"), "frame");
	off = rev_off(w, bg, idx);
	ap = MID(MSG1(id, host, "viewIn:", id, w), "taskApplet");
	MV(ap, "layoutSubtreeIfNeeded");
	its = MID(ap, "items");
	btns = MID(ap, "taskButtons");
	for (j = 0, m = 0, ni = mak4_count(its), nb = mak4_count(btns);
	     j < nb && m < ni; j++, m++) {
		it = mak4_at(its, m);
		while (m < ni && MSG1(unsigned char, mak4_get(it, "role"),
		                      "isEqual:", id, (id)CFSTR("spacer")))
			if (++m < ni)
				it = mak4_at(its, m);
		if (m >= ni)
			break;
		f = MSG2(CGRect, mak4_at(btns, j),
		         "convertRect:toView:", CGRect,
		         MSG(CGRect, mak4_at(btns, j), "iconRect"), id, nil);
		t.icon = MSG1(CGRect, w, "convertRectToScreen:", CGRect, f);
		t.icon.origin.x += off.x;
		t.icon.origin.y = top - CGRectGetMaxY(t.icon) - off.y;
		t.screen = scr;
		t.screen.origin.y = top - CGRectGetMaxY(scr);
		t.icon = clamp_rect(t.icon, t.screen);
		if (!validrect(t.icon) || !validrect(t.screen))
			continue;
		pids = mak4_get(it, "pids");
		for (k = 0, np = mak4_count(pids); k < np; k++) {
			if (psnforpid(MSG(int, mak4_at(pids, k), "intValue"),
			              t.psn))
				continue;
			if (!q) {
				CFDataAppendBytes(out, (const UInt8 *)&t,
				                  sizeof(t));
			} else if (!memcmp(t.psn, q->psn, sizeof(t.psn))) {
				ov = validrect(q->bounds) ?
				             CGRectIntersection(q->bounds,
				                                t.screen) :
				             CGRectNull;
				a = CGRectIsNull(ov) ?
				            0.0 :
				            ov.size.width * ov.size.height;
				if (a > *barea) {
					*barea = a;
					*best = t;
					*matched = 1;
				}
			}
		}
	}
}

static void
scan(void *val, const struct Mak4MinimizeQuery *q, CFMutableDataRef out)
{
	id host = val, wins, scrs, bg = nil;
	Ivar iv, bg_iv;
	unsigned long i, nw;
	double top, barea = -1.0;
	struct Mak4MinimizeTarget best = { 0 };
	int matched = 0;

	if (!val || !out)
		return;
	if (!psnforpid)
		psnforpid = dlsym(RTLD_DEFAULT, "GetProcessForPID");
	scrs = MID(CLS("NSScreen"), "screens");
	if (!psnforpid || !mak4_count(scrs) ||
	    !(iv = class_getInstanceVariable(object_getClass(host),
	                                     "_windows")))
		return;
	if ((bg_iv = class_getInstanceVariable(object_getClass(host),
	                                       "_background")))
		bg = object_getIvar(host, bg_iv);
	top = CGRectGetMaxY(MSG(CGRect, mak4_at(scrs, 0), "frame"));
	wins = object_getIvar(host, iv);
	for (i = 0, nw = mak4_count(wins); i < nw; i++)
		scan_win(host, mak4_at(wins, i), i, bg, top, q, out, &best,
		         &barea, &matched);
	if (q && matched)
		CFDataAppendBytes(out, (const UInt8 *)&best, sizeof(best));
}

CFDataRef
mak4_minimize_targets(void *val)
{
	CFMutableDataRef d = CFDataCreateMutable(NULL, 0);

	if (d)
		scan(val, NULL, d);
	return d;
}

CFDataRef
mak4_minimize_targets_query(void *val, CFDataRef req)
{
	CFMutableDataRef d;
	struct Mak4MinimizeQuery q;

	if (!req || !CFDataGetLength(req))
		return mak4_minimize_targets(val);
	d = CFDataCreateMutable(NULL, 0);
	if (d && CFDataGetLength(req) == (CFIndex)sizeof(q)) {
		memcpy(&q, CFDataGetBytePtr(req), sizeof(q));
		scan(val, &q, d);
	}
	return d;
}
