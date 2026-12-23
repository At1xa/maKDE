#include <ApplicationServices/ApplicationServices.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <stdlib.h>
#include <sys/types.h>
#include "../objc.h"
#include "native-overview.h"
#define UPD(o, v)                                                           \
        ((o)->showing != !!(v) && ((o)->generation++, (o)->showing = !!(v), \
                                   (o)->changed) ?                          \
                 (o)->changed((o)->showing) :                               \
                 (void)0)
typedef struct mkd_overview Ov;
struct ov_pend {
	struct ov_pend *next;
	Ov *o;
	pid_t pid;
};
static struct ov_pend *pend;
static void
rcv(AXObserverRef ob, AXUIElementRef el, CFStringRef nm, void *ctx)
{
	Ov *o = ctx;
	(void)ob, (void)el, o->generation++,
		UPD(o, !CFEqual(nm, CFSTR("AXExposeExit")));
}
static int
probe(AXUIElementRef app)
{
	CFTypeRef c = 0, s;
	CFIndex i, n;
	int on = 0;
	if (AXUIElementCopyAttributeValue(app, kAXChildrenAttribute, &c) || !c)
		return 0;
	for (i = 0, n = CFGetTypeID(c) == CFArrayGetTypeID() ?
	                        CFArrayGetCount((CFArrayRef)c) :
	                        0;
	     i < n && !on; i++)
		if (s = 0,
		    AXUIElementCopyAttributeValue(
			    (AXUIElementRef)CFArrayGetValueAtIndex(
				    (CFArrayRef)c, i),
			    kAXSubroleAttribute, &s),
		    s) {
			on = CFEqual(s, CFSTR("AXMissionControlGroup")) ||
			     CFEqual(s, CFSTR("AXExposeWindowGroup"));
			CFRelease(s);
		}
	CFRelease(c);
	return on;
}
static int
add_notifs(AXObserverRef obs, AXUIElementRef app, Ov *o)
{
	static CFStringRef const ev[4] = { CFSTR("AXExposeShowAllWindows"),
	                                   CFSTR("AXExposeShowFrontWindows"),
	                                   CFSTR("AXExposeShowDesktop"),
	                                   CFSTR("AXExposeExit") };
	AXError e;
	unsigned i;
	for (i = 0; i < 4; i++)
		if ((e = AXObserverAddNotification(obs, app, ev[i], o)) &&
		    e != kAXErrorNotificationAlreadyRegistered)
			return 0;
	return 1;
}
static struct ov_pend *
pend_add(Ov *o, pid_t pid)
{
	struct ov_pend *p = malloc(sizeof(*p));
	if (p)
		*p = (struct ov_pend){ pend, o, pid }, pend = p;
	return p;
}
static Ov *
pend_take(struct ov_pend *p)
{
	struct ov_pend **lk;
	Ov *o;
	for (lk = &pend; *lk && *lk != p; lk = &(*lk)->next)
		;
	if (*lk)
		*lk = p->next;
	o = p->o;
	free(p);
	return o;
}
static void
stop_src(Ov *o)
{
	struct ov_pend *p;
	for (p = pend; p; p = p->next)
		if (p->o == o)
			p->o = NULL;
	o->generation++;
	o->pid = 0;
	if (o->observer) {
		CFRunLoopRemoveSource(CFRunLoopGetMain(),
		                      AXObserverGetRunLoopSource(o->observer),
		                      kCFRunLoopCommonModes);
		CFRelease(o->observer);
		o->observer = 0;
	}
	if (o->application) {
		CFRelease(o->application);
		o->application = 0;
	}
}
static void
ov_submit(Ov *o, long qos, void (^work)(void))
{
	if (o && o->probe_submit)
		o->probe_submit(work);
	else
		dispatch_async(dispatch_get_global_queue(qos, 0), work);
}
static void
ov_probe_async(Ov *o, unsigned int g)
{
	AXUIElementRef app = (AXUIElementRef)CFRetain(o->application);
	struct ov_pend *p = pend_add(o, 0);
	if (!p)
		return CFRelease(app);
	ov_submit(o, QOS_CLASS_USER_INITIATED, ^{
	  int on = probe(app);
	  dispatch_async(dispatch_get_main_queue(), ^{
	    Ov *live = pend_take(p);
	    if (live && live->generation == g && on)
		    UPD(live, 1);
	    CFRelease(app);
	  });
	});
}
static void
overview_refresh(Ov *o, int sync, int force)
{
	id a;
	pid_t cur;
	AXObserverRef obs = 0;
	AXUIElementRef app;
	unsigned int g;
	struct ov_pend *p;
	if (!o)
		return;
	a = MID(MSG1(id, CLS("NSRunningApplication"),
	             "runningApplicationsWithBundleIdentifier:", id,
	             (id)CFSTR("com.apple.dock")),
	        "firstObject");
	cur = MSG(pid_t, a, "processIdentifier");
	if (!force) {
		for (p = pend; p && !(p->o == o && p->pid == cur); p = p->next)
			;
		if (cur && ((cur == o->pid && o->observer) || (!sync && p)))
			return;
	}
	stop_src(o);
	UPD(o, 0);
	if (!cur || AXObserverCreate(cur, rcv, &obs) || !obs)
		return;
	if (!(app = AXUIElementCreateApplication(cur)))
		return CFRelease(obs);
	AXUIElementSetMessagingTimeout(app, .2f);
	if (sync) {
		o->pid = cur;
		o->observer = obs;
		o->application = app;
		if (!add_notifs(obs, app, o))
			return stop_src(o);
		return CFRunLoopAddSource(CFRunLoopGetMain(),
		                          AXObserverGetRunLoopSource(obs),
		                          kCFRunLoopCommonModes),
		       probe(app) ? UPD(o, 1) : (void)0;
	}
	if (g = o->generation, !(p = pend_add(o, cur))) {
		CFRelease(obs);
		return CFRelease(app);
	}
	ov_submit(o, QOS_CLASS_USER_INTERACTIVE, ^{
	  int ok = add_notifs(obs, app, o);
	  dispatch_async(dispatch_get_main_queue(), ^{
	    Ov *live = pend_take(p);
	    if (!ok || !live || live->generation != g)
		    return CFRelease(obs), CFRelease(app);
	    live->pid = cur, live->observer = obs, live->application = app,
	    CFRunLoopAddSource(CFRunLoopGetMain(),
			       AXObserverGetRunLoopSource(obs),
			       kCFRunLoopCommonModes),
	    ov_probe_async(live, g);
	  });
	});
}
void
mkd_overview_refresh(Ov *o, int sync)
{
	overview_refresh(o, sync, 0);
}
void
mkd_overview_reattach(Ov *o, int sync)
{
	overview_refresh(o, sync, 1);
}
void
mkd_overview_pause(Ov *o)
{
	if (o) {
		stop_src(o);
		o->showing = 0;
	}
}
void
mkd_overview_stop(Ov *o)
{
	if (o) {
		stop_src(o);
		mkd_assign_block(&o->changed, 0);
		o->showing = 0;
	}
}
