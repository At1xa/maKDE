#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../dock/minimize-target.h"
#include "../objc.h"
#include "minimize-targets.h"

static int (*psnforpid)(int, void *);
static int (*pidforpsn)(const void *, pid_t *);

static int
valid_rect(CGRect r)
{
	return isfinite(r.origin.x) && isfinite(r.origin.y) &&
	       isfinite(CGRectGetMaxX(r)) && isfinite(CGRectGetMaxY(r)) &&
	       r.size.width > 0 && r.size.height > 0;
}

static void
pick_best(const struct Mak4MinimizeQuery *qp,
          const struct Mak4MinimizeTarget *t, struct Mak4MinimizeTarget *best,
          double *best_area, int *hit)
{
	CGRect ov = valid_rect(qp->bounds) ?
	                    CGRectIntersection(qp->bounds, t->screen) :
	                    CGRectNull;
	double area = CGRectIsNull(ov) ? 0 : ov.size.width * ov.size.height;

	if (area > *best_area) {
		*best_area = area;
		*best = *t;
		*hit = 1;
	}
}

CFDataRef
mak4_minimize_targets_query(id host, id wins, const CGRect *base_frames,
                            size_t base_frame_count, id cur, CFDataRef req)
{
	CFMutableDataRef out = CFDataCreateMutable(NULL, 0);
	id scrs, w, ap, its, btns, it, pids, btn;
	struct Mak4MinimizeQuery q;
	struct Mak4MinimizeTarget t, best = { 0 };
	const struct Mak4MinimizeQuery *qp = NULL;
	size_t i, j, m, k, nw, ni, nb;
	double top, best_area = -1, qarea = 0;
	int hit = 0, have_target = 0, use_cur = 0;
	pid_t target_pid = 0;
	CGRect s, wf, bf, *ic = &t.icon, *sc = &t.screen;
	CGPoint off;

	if (!out)
		return out;
	if (req && CFDataGetLength(req)) {
		if (CFDataGetLength(req) != (CFIndex)sizeof(q))
			return out;
		memcpy(&q, CFDataGetBytePtr(req), sizeof(q));
		qp = &q;
		if (valid_rect(qp->bounds))
			qarea = qp->bounds.size.width * qp->bounds.size.height;
	}
	if (!psnforpid)
		psnforpid = dlsym(RTLD_DEFAULT, "GetProcessForPID");
	if (!pidforpsn)
		pidforpsn = dlsym(RTLD_DEFAULT, "GetProcessPID");
	have_target = qp && pidforpsn && !pidforpsn(qp->psn, &target_pid) &&
	              target_pid > 0;
	scrs = mak4_screens();
	if ((!have_target && !psnforpid) || !mak4_count(scrs) ||
	    !(nw = mak4_count(wins)))
		return out;
	top = CGRectGetMaxY(mak4_frame(mak4_at(scrs, 0)));
	use_cur = cur && mak4_count(cur) > 0;
	for (i = use_cur ? MSG(size_t, cur, "firstIndex") : 0; i < nw;
	     i = use_cur ? MSG1(size_t, cur, "indexGreaterThanIndex:", size_t,
	                        i) :
	                   i + 1) {
		w = mak4_at(wins, i);
		if (!use_cur && !MB(w, "isOnActiveSpace"))
			continue;
		off = CGPointZero;
		s = mak4_frame(MID(w, "screen"));
		if (base_frames && i < base_frame_count &&
		    mak4_responds(w, "isVisible") && !mak4_visible(w)) {
			wf = mak4_frame(w);
			bf = base_frames[i];
			if (valid_rect(bf))
				off = CGPointMake(bf.origin.x - wf.origin.x,
				                  bf.origin.y - wf.origin.y);
		}
		ap = MID(MSG1(id, host, "viewIn:", id, w), "taskApplet");
		if (MB(ap, "needsLayout"))
			MV(ap, "layoutSubtreeIfNeeded");
		its = MID(ap, "items");
		btns = MID(ap, "taskButtons");
		ni = mak4_count(its);
		nb = mak4_count(btns);
		for (j = 0, m = 0; j < nb && m < ni; j++, m++) {
			while (m < ni &&
			       mak4_eq(mak4_get((it = mak4_at(its, m)),
			                        "role"),
			               (id)CFSTR("spacer")))
				m++;
			if (m >= ni ||
			    !mak4_count((pids = mak4_get(it, "pids"))))
				continue;
			if (have_target) {
				size_t np = mak4_count(pids);
				for (k = 0; k < np; k++)
					if (MSG(int, mak4_at(pids, k),
					        "intValue") == target_pid)
						break;
				if (k == np)
					continue;
			}
			btn = mak4_at(btns, j);
			*ic = MSG1(CGRect, w, "convertRectToScreen:", CGRect,
			           MSG2(CGRect, btn,
			                "convertRect:toView:", CGRect,
			                MRECT(btn, "iconRect"), id, 0));
			ic->origin.x += off.x;
			ic->origin.y = top - CGRectGetMaxY(*ic) - off.y;
			*sc = s;
			sc->origin.y = top - CGRectGetMaxY(s);
			ic->size.width = fmin(ic->size.width, sc->size.width);
			ic->size.height =
				fmin(ic->size.height, sc->size.height);
			ic->origin.x = fmax(
				sc->origin.x,
				fmin(ic->origin.x,
				     CGRectGetMaxX(*sc) - ic->size.width));
			ic->origin.y = fmax(
				sc->origin.y,
				fmin(ic->origin.y,
				     CGRectGetMaxY(*sc) - ic->size.height));
			if (!valid_rect(*ic) || !valid_rect(*sc))
				continue;
			if (have_target) {
				memcpy(t.psn, qp->psn, sizeof(t.psn));
				pick_best(qp, &t, &best, &best_area, &hit);
				break;
			}
			for (k = 0; k < mak4_count(pids); k++) {
				if (psnforpid(MSG(int, mak4_at(pids, k),
				                  "intValue"),
				              t.psn))
					continue;
				if (!qp)
					CFDataAppendBytes(out, (void *)&t,
					                  sizeof(t));
				else if (!memcmp(t.psn, qp->psn,
				                 sizeof(t.psn)))
					pick_best(qp, &t, &best, &best_area,
					          &hit);
			}
		}
		if (have_target && hit && (!qarea || best_area >= qarea))
			break;
	}
	if (qp && hit)
		CFDataAppendBytes(out, (void *)&best, sizeof(best));
	return out;
}
