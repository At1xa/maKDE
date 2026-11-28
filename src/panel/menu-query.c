#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <dispatch/dispatch.h>
#include <stdlib.h>

#include "menu-query.h"

struct mak4_menu_query { int stopped, references; void (^finished)(CFArrayRef); };

CFArrayRef mak4_menu_query_items(AXUIElementRef app, mak4_menu_attribute attribute) {
	CFMutableArrayRef items = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	CFTypeRef bar = NULL, children = NULL, title, enabled;
	CFIndex i, count;
	const void *keys[] = { CFSTR("element"), CFSTR("title"), CFSTR("enabled") }, *values[3];
	if (!items) abort();
	if (attribute(app, kAXMenuBarAttribute, &bar) || !bar ||
	    attribute((AXUIElementRef)bar, kAXChildrenAttribute, &children) ||
	    !children || CFGetTypeID(children) != CFArrayGetTypeID()) goto done;
	count = CFArrayGetCount(children);
	for (i = 0; i < count; i++) {
		AXUIElementRef el = (AXUIElementRef)CFArrayGetValueAtIndex(children, i);
		title = enabled = NULL;
		attribute(el, kAXTitleAttribute, &title);
		attribute(el, kAXEnabledAttribute, &enabled);
		if (title && CFGetTypeID(title) == CFStringGetTypeID() &&
		    CFStringGetLength(title) && !CFEqual(title, CFSTR("Apple"))) {
			CFDictionaryRef item;
			values[0] = el; values[1] = title;
			values[2] = enabled && CFGetTypeID(enabled) == CFBooleanGetTypeID() ? enabled : kCFBooleanTrue;
			if (!(item = CFDictionaryCreate(NULL, keys, values, 3,
			    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks))) abort();
			CFArrayAppendValue(items, item);
			CFRelease(item);
		}
		if (title) CFRelease(title);
		if (enabled) CFRelease(enabled);
	}
done:
	if (children) CFRelease(children);
	if (bar) CFRelease(bar);
	return items;
}

static void release(struct mak4_menu_query *q) {
	if (__atomic_sub_fetch(&q->references, 1, __ATOMIC_ACQ_REL)) return;
	if (q->finished) Block_release(q->finished);
	free(q);
}

struct mak4_menu_query *mak4_menu_query_start(pid_t pid, mak4_menu_attribute attr, void (^finished)(CFArrayRef)) {
	struct mak4_menu_query *q = calloc(1, sizeof(*q));
	if (!q) abort();
	q->references = 2;
	q->finished = finished ? Block_copy(finished) : NULL;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
		AXUIElementRef app = AXUIElementCreateApplication(pid);
		CFArrayRef items;
		AXUIElementSetMessagingTimeout(app, .5);
		items = mak4_menu_query_items(app, attr);
		CFRelease(app);
		dispatch_async(dispatch_get_main_queue(), ^{
			if (!__atomic_load_n(&q->stopped, __ATOMIC_ACQUIRE) && q->finished) q->finished(items);
			CFRelease(items);
			release(q);
		});
	});
	return q;
}

void mak4_menu_query_stop(struct mak4_menu_query *q) {
	if (!q || __atomic_exchange_n(&q->stopped, 1, __ATOMIC_ACQ_REL)) return;
	release(q);
}
