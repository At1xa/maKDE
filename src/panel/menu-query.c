#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <dispatch/dispatch.h>
#include <stdlib.h>

#include "menu-query.h"

struct mak4_menu_query {
	int stopped, references;
	void (^finished)(CFArrayRef);
};

CFArrayRef
mak4_menu_query_items(AXUIElementRef app, mak4_menu_attribute attribute)
{
	CFMutableArrayRef items = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	CFTypeRef bar = NULL, children = NULL, title, enabled;
	CFIndex i, count;
	const void *keys[] = { CFSTR("element"), CFSTR("title"), CFSTR("enabled") };
	const void *values[3];

	if (!items) abort();
	if (attribute(app, kAXMenuBarAttribute, &bar) || !bar ||
	    attribute((AXUIElementRef)bar, kAXChildrenAttribute, &children) ||
	    !children || CFGetTypeID(children) != CFArrayGetTypeID())
		goto done;
	count = CFArrayGetCount(children);
	for (i = 0; i < count; i++) {
		AXUIElementRef element = (AXUIElementRef)CFArrayGetValueAtIndex(children, i);
		title = enabled = NULL;
		attribute(element, kAXTitleAttribute, &title);
		attribute(element, kAXEnabledAttribute, &enabled);
		if (title && CFGetTypeID(title) == CFStringGetTypeID() &&
		    CFStringGetLength(title) && !CFEqual(title, CFSTR("Apple"))) {
			CFDictionaryRef item;
			values[0] = element; values[1] = title;
			values[2] = enabled && CFGetTypeID(enabled) == CFBooleanGetTypeID() ?
			    enabled : kCFBooleanTrue;
			if (!(item = CFDictionaryCreate(NULL, keys, values, 3,
			    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks)))
				abort();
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

static void
release(struct mak4_menu_query *query)
{
	if (__atomic_sub_fetch(&query->references, 1, __ATOMIC_ACQ_REL)) return;
	if (query->finished) Block_release(query->finished);
	free(query);
}

struct mak4_menu_query *
mak4_menu_query_start(pid_t pid, mak4_menu_attribute attribute, void (^finished)(CFArrayRef))
{
	struct mak4_menu_query *query = calloc(1, sizeof(*query));
	if (!query) abort();
	query->references = 2;
	query->finished = finished ? Block_copy(finished) : NULL;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
		AXUIElementRef app = AXUIElementCreateApplication(pid);
		CFArrayRef items;
		AXUIElementSetMessagingTimeout(app, .5);
		items = mak4_menu_query_items(app, attribute);
		CFRelease(app);
		dispatch_async(dispatch_get_main_queue(), ^{
			if (!__atomic_load_n(&query->stopped, __ATOMIC_ACQUIRE) && query->finished)
				query->finished(items);
			CFRelease(items);
			release(query);
		});
	});
	return query;
}

void
mak4_menu_query_stop(struct mak4_menu_query *query)
{
	if (!query || __atomic_exchange_n(&query->stopped, 1, __ATOMIC_ACQ_REL)) return;
	release(query);
}
