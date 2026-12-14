#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <stdlib.h>

#include "menu-query.h"

struct mak4_menu_query {
	int stop, refs;
	void (^done)(CFArrayRef);
};

static CFArrayRef
ax_copy_children(AXUIElementRef element, mak4_menu_attribute attr)
{
	CFTypeRef children = 0;

	if (!attr(element, kAXChildrenAttribute, &children) && children &&
	    CFGetTypeID(children) == CFArrayGetTypeID())
		return (CFArrayRef)children;
	if (children)
		CFRelease(children);
	return 0;
}

static void
menu_query_release(struct mak4_menu_query *q)
{
	if (__atomic_sub_fetch(&q->refs, 1, __ATOMIC_ACQ_REL))
		return;
	if (q->done)
		Block_release(q->done);
	free(q);
}

/* Appends a menu-bar item unless it is untitled or the Apple menu. */
static void
menu_query_add(CFMutableArrayRef items, AXUIElementRef element,
               CFTypeRef title, CFTypeRef enabled)
{
	const void *keys[] = { CFSTR("element"), CFSTR("title"),
	                       CFSTR("enabled") };
	const void *values[3];
	CFDictionaryRef item;

	if (!title || CFGetTypeID(title) != CFStringGetTypeID() ||
	    !CFStringGetLength(title) || CFEqual(title, CFSTR("Apple")))
		return;
	values[0] = element;
	values[1] = title;
	if (enabled && CFGetTypeID(enabled) == CFBooleanGetTypeID())
		values[2] = enabled;
	else
		values[2] = kCFBooleanTrue;
	item = CFDictionaryCreate(0, keys, values, 3,
	                          &kCFTypeDictionaryKeyCallBacks,
	                          &kCFTypeDictionaryValueCallBacks);
	if (!item)
		abort();
	CFArrayAppendValue(items, item);
	CFRelease(item);
}

static CFMutableArrayRef
menu_query_collect(pid_t pid, mak4_menu_attribute attr)
{
	AXUIElementRef app = AXUIElementCreateApplication(pid);
	CFMutableArrayRef items =
		CFArrayCreateMutable(0, 0, &kCFTypeArrayCallBacks);
	CFTypeRef bar = 0, title, enabled;
	CFArrayRef children = 0, attrs = 0, values;
	CFIndex i, n;
	const void *names[] = { kAXTitleAttribute, kAXEnabledAttribute };

	if (attr == AXUIElementCopyAttributeValue)
		attrs = CFArrayCreate(0, names, 2, &kCFTypeArrayCallBacks);
	if (!items)
		abort();
	AXUIElementSetMessagingTimeout(app, .5);
	if (!attr(app, kAXMenuBarAttribute, &bar) && bar)
		children = ax_copy_children((AXUIElementRef)bar, attr);
	n = children ? CFArrayGetCount(children) : 0;
	for (i = 0; i < n; i++) {
		AXUIElementRef el =
			(AXUIElementRef)CFArrayGetValueAtIndex(children, i);

		values = 0;
		title = 0;
		enabled = 0;
		if (attrs &&
		    !AXUIElementCopyMultipleAttributeValues(el, attrs, 0,
		                                            &values) &&
		    values && CFArrayGetCount(values) == 2) {
			title = CFArrayGetValueAtIndex(values, 0);
			enabled = CFArrayGetValueAtIndex(values, 1);
		} else {
			if (values)
				CFRelease(values);
			values = 0;
			attr(el, kAXTitleAttribute, &title);
			attr(el, kAXEnabledAttribute, &enabled);
		}
		menu_query_add(items, el, title, enabled);
		if (values) {
			CFRelease(values);
		} else {
			if (title)
				CFRelease(title);
			if (enabled)
				CFRelease(enabled);
		}
	}
	if (attrs)
		CFRelease(attrs);
	if (children)
		CFRelease(children);
	if (bar)
		CFRelease(bar);
	CFRelease(app);
	return items;
}

struct mak4_menu_query *
mak4_menu_query_start(pid_t pid, mak4_menu_attribute attr,
                      void (^done)(CFArrayRef))
{
	struct mak4_menu_query *q = calloc(1, sizeof(*q));
	dispatch_queue_t queue =
		dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0);

	if (!q)
		abort();
	q->refs = 2;
	q->done = done ? Block_copy(done) : 0;
	dispatch_async(queue, ^{
	  CFMutableArrayRef items = menu_query_collect(pid, attr);

	  dispatch_async(dispatch_get_main_queue(), ^{
	    if (!__atomic_load_n(&q->stop, __ATOMIC_ACQUIRE) && q->done)
		    q->done(items);
	    CFRelease(items);
	    menu_query_release(q);
	  });
	});
	return q;
}

void
mak4_menu_query_stop(struct mak4_menu_query *q)
{
	if (q && !__atomic_exchange_n(&q->stop, 1, __ATOMIC_ACQ_REL))
		menu_query_release(q);
}
