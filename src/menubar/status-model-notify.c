#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdlib.h>

#include "status-model-notify.h"

struct Snapshot {
	id view;
	CFArrayRef children;
};

static void
release(struct Snapshot *snapshot)
{
	if (snapshot->children)
		CFRelease(snapshot->children);
	CFRelease(snapshot->view);
}

static void
notify(id view, SEL selector)
{
	struct Snapshot snapshot __attribute__((cleanup(release))) =
	    {(id)CFRetain(view), NULL};
	CFArrayRef children;
	CFIndex i;

	children = (CFArrayRef)((id (*)(id, SEL))objc_msgSend)(view,
	    sel_registerName("subviews"));
	if (children && CFArrayGetCount(children)) {
		snapshot.children = CFArrayCreateCopy(NULL, children);
		if (!snapshot.children)
			abort();
	}
	if (((signed char (*)(id, SEL, SEL))objc_msgSend)(view,
	    sel_registerName("respondsToSelector:"), selector))
		((void (*)(id, SEL))objc_msgSend)(view, selector);
	for (i = 0; snapshot.children &&
	    i < CFArrayGetCount(snapshot.children); i++)
		notify((id)CFArrayGetValueAtIndex(snapshot.children, i),
		    selector);
}

void
mak4_status_model_notify(void *view, const char *selector)
{
	if (view && selector)
		notify(view, sel_registerName(selector));
}
