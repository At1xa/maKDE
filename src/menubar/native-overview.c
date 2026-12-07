#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>

#include "../objc.h"
#include "native-overview.h"

static pid_t
dock_pid(void)
{
	id apps = MSG1(id, CLS("NSRunningApplication"),
	               "runningApplicationsWithBundleIdentifier:", id,
	               (id)CFSTR("com.apple.dock"));
	id first = apps ? MSG(id, apps, "firstObject") : 0;

	return first ? MSG(pid_t, first, "processIdentifier") : 0;
}

static void
update(struct mak4_overview *overview, int active)
{
	active = active ? 1 : 0;
	if (active == overview->showing)
		return;
	overview->generation++;
	overview->showing = active;
	if (overview->changed)
		overview->changed(active);
}

static void
receive(AXObserverRef observer, AXUIElementRef element, CFStringRef name,
        void *context)
{
	struct mak4_overview *overview = context;

	(void)observer;
	(void)element;
	overview->generation++;
	update(overview, !CFEqual(name, CFSTR("AXExposeExit")));
}

static int
probe_children(AXUIElementRef application)
{
	CFTypeRef children = NULL, subrole;
	CFIndex i, count;
	int active = 0;

	if (AXUIElementCopyAttributeValue(application, kAXChildrenAttribute,
	                                  &children) != kAXErrorSuccess ||
	    !children)
		return 0;
	if (CFGetTypeID(children) == CFArrayGetTypeID()) {
		count = CFArrayGetCount((CFArrayRef)children);
		for (i = 0; i < count && !active; i++) {
			subrole = NULL;
			AXUIElementCopyAttributeValue(
				(AXUIElementRef)CFArrayGetValueAtIndex(
					(CFArrayRef)children, i),
				kAXSubroleAttribute, &subrole);
			if (subrole) {
				active = CFEqual(subrole, CFSTR("AXMissionCont"
				                                "rolGroup")) ||
				         CFEqual(subrole,
				                 CFSTR("AXExposeWindowGroup"));
				CFRelease(subrole);
			}
		}
	}
	CFRelease(children);
	return active;
}

static void
stop_source(struct mak4_overview *overview)
{
	overview->generation++;
	if (overview->observer) {
		CFRunLoopRemoveSource(
			CFRunLoopGetMain(),
			AXObserverGetRunLoopSource(overview->observer),
			kCFRunLoopCommonModes);
		CFRelease(overview->observer);
		overview->observer = NULL;
	}
	if (overview->application) {
		CFRelease(overview->application);
		overview->application = NULL;
	}
	overview->pid = 0;
}

int
mak4_overview_active(const struct mak4_overview *overview)
{
	return overview ? overview->showing : 0;
}

void
mak4_overview_refresh(struct mak4_overview *overview, int sync_seed)
{
	static CFStringRef const names[] = {
		CFSTR("AXExposeShowAllWindows"),
		CFSTR("AXExposeShowFrontWindows"),
		CFSTR("AXExposeShowDesktop"),
		CFSTR("AXExposeExit"),
	};
	pid_t current;
	AXUIElementRef application;
	unsigned int generation;
	size_t i;

	if (!overview)
		return;
	current = dock_pid();
	if (overview->observer && current == overview->pid)
		return;
	stop_source(overview);
	update(overview, 0);
	if (!(overview->pid = current))
		return;
	if (AXObserverCreate(current, receive, &overview->observer) !=
	            kAXErrorSuccess ||
	    !overview->observer) {
		overview->observer = NULL;
		return;
	}
	if (!(overview->application = AXUIElementCreateApplication(current))) {
		stop_source(overview);
		return;
	}
	AXUIElementSetMessagingTimeout(overview->application, 0.2f);
	for (i = 0; i < sizeof(names) / sizeof(*names); i++) {
		AXError err = AXObserverAddNotification(overview->observer,
		                                        overview->application,
		                                        names[i], overview);

		if (err != kAXErrorSuccess &&
		    err != kAXErrorNotificationAlreadyRegistered) {
			stop_source(overview);
			return;
		}
	}
	CFRunLoopAddSource(CFRunLoopGetMain(),
	                   AXObserverGetRunLoopSource(overview->observer),
	                   kCFRunLoopCommonModes);
	/* Seed when enabled while Mission Control is already open. */
	if (sync_seed) {
		if (probe_children(overview->application))
			update(overview, 1);
		return;
	}
	application = (AXUIElementRef)CFRetain(overview->application);
	generation = overview->generation;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
	               ^{
			 int active = probe_children(application);

			 CFRelease(application);
			 if (active)
				 dispatch_async(dispatch_get_main_queue(), ^{
				   if (overview->generation == generation)
					   update(overview, 1);
				 });
		       });
}

void
mak4_overview_start(struct mak4_overview *overview, int sync_seed,
                    void (^callback)(int))
{
	if (!overview)
		return;
	if (overview->changed) {
		Block_release(overview->changed);
		overview->changed = NULL;
	}
	if (callback)
		overview->changed = Block_copy(callback);
	mak4_overview_refresh(overview, sync_seed);
}

void
mak4_overview_stop(struct mak4_overview *overview)
{
	if (!overview)
		return;
	stop_source(overview);
	if (overview->changed) {
		Block_release(overview->changed);
		overview->changed = NULL;
	}
	overview->showing = 0;
}
