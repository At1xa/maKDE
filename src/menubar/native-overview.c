#include <ApplicationServices/ApplicationServices.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <sys/types.h>
#include "../objc.h"
#include "native-overview.h"
#define AXCP AXUIElementCopyAttributeValue
#define CS CFSTR
#define CE CFEqual
#define RL(fn, o)                                             \
        fn(CFRunLoopGetMain(), AXObserverGetRunLoopSource(o), \
           kCFRunLoopCommonModes)
#define UPD(o, v)                                                           \
        ((o)->showing != !!(v) && ((o)->generation++, (o)->showing = !!(v), \
                                   (o)->changed) ?                          \
                 (o)->changed((o)->showing) :                               \
                 (void)0)
typedef struct mak4_overview Ov;
static void
rcv(AXObserverRef ob, AXUIElementRef el, CFStringRef nm, void *ctx)
{
	Ov *o = ctx;
	(void)ob, (void)el, o->generation++,
		UPD(o, !CE(nm, CS("AXExposeExit")));
}
static int
probe(AXUIElementRef app)
{
	CFTypeRef c = 0, s;
	CFIndex i, n;
	int on = 0;
	if (AXCP(app, kAXChildrenAttribute, &c) || !c)
		return 0;
	if (CFGetTypeID(c) == CFArrayGetTypeID())
		for (i = 0, n = CFArrayGetCount((CFArrayRef)c); i < n && !on;
		     i++)
			if (s = 0,
			    AXCP((AXUIElementRef)CFArrayGetValueAtIndex(
					 (CFArrayRef)c, i),
			         kAXSubroleAttribute, &s),
			    s)
				on = CE(s, CS("AXMissionControlGroup")) ||
				     CE(s, CS("AXExposeWindowGroup")),
				CFRelease(s);
	return CFRelease(c), on;
}
static void
stop_src(Ov *o)
{
	o->generation++, o->pid = 0;
	if (o->observer)
		RL(CFRunLoopRemoveSource, o->observer), CFRelease(o->observer),
			o->observer = 0;
	o->application ? (CFRelease(o->application), o->application = 0) : 0;
}
void
mak4_overview_refresh(Ov *o, int sync)
{
	static CFStringRef const ev[4] = { CS("AXExposeShowAllWindows"),
	                                   CS("AXExposeShowFrontWindows"),
	                                   CS("AXExposeShowDesktop"),
	                                   CS("AXExposeExit") };
	id a;
	pid_t cur;
	AXUIElementRef app;
	AXError e;
	unsigned int g, i;
	if (!o)
		return;
	a = MID(MSG1(id, CLS("NSRunningApplication"),
	             "runningApplicationsWithBundleIdentifier:", id,
	             (id)CS("com.apple.dock")),
	        "firstObject");
	if ((cur = MSG(pid_t, a, "processIdentifier")) == o->pid &&
	    o->observer)
		return;
	stop_src(o), UPD(o, 0);
	if (!(o->pid = cur) || AXObserverCreate(cur, rcv, &o->observer) ||
	    !o->observer)
		return (void)(o->observer = 0);
	if (!(o->application = AXUIElementCreateApplication(cur)))
		return stop_src(o);
	for (AXUIElementSetMessagingTimeout(o->application, .2f), i = 0; i < 4;
	     i++)
		if ((e = AXObserverAddNotification(o->observer, o->application,
		                                   ev[i], o)) &&
		    e != kAXErrorNotificationAlreadyRegistered)
			return stop_src(o);
	RL(CFRunLoopAddSource, o->observer);
	if (sync)
		return probe(o->application) ? UPD(o, 1) : (void)0;
	app = (AXUIElementRef)CFRetain(o->application), g = o->generation;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
	               ^{
			 int on = probe(app);
			 if (CFRelease(app), on)
				 dispatch_async(dispatch_get_main_queue(), ^{
				   o->generation == g ? UPD(o, 1) : (void)0;
				 });
		       });
}
void
mak4_overview_stop(Ov *o)
{
	o ? (stop_src(o), mak4_assign_block(&o->changed, 0), o->showing = 0) :
	    0;
}
