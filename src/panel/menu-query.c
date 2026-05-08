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
	CFMutableArrayRef items;
	CFTypeRef bar = NULL, children = NULL, title, enabled;
	CFDictionaryRef item;
	AXUIElementRef element;
	CFIndex i, count;
	const void *keys[] = {
		CFSTR("element"), CFSTR("title"), CFSTR("enabled")
	};
	const void *values[3];

	items = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	if (!items)
		abort();
	if (attribute(app, kAXMenuBarAttribute, &bar) || !bar ||
	    attribute((AXUIElementRef)bar, kAXChildrenAttribute, &children) ||
	    !children || CFGetTypeID(children) != CFArrayGetTypeID())
		goto done;
	count = CFArrayGetCount(children);
	for (i = 0; i < count; i++) {
		element = (AXUIElementRef)CFArrayGetValueAtIndex(children, i);
		title = enabled = NULL;
		attribute(element, kAXTitleAttribute, &title);
		attribute(element, kAXEnabledAttribute, &enabled);
		if (title && CFGetTypeID(title) == CFStringGetTypeID() &&
		    CFStringGetLength(title) &&
		    !CFEqual(title, CFSTR("Apple"))) {
			values[0] = element;
			values[1] = title;
			values[2] = enabled && CFGetTypeID(enabled) ==
			    CFBooleanGetTypeID() ? enabled : kCFBooleanTrue;
			item = CFDictionaryCreate(NULL, keys, values, 3,
			    &kCFTypeDictionaryKeyCallBacks,
			    &kCFTypeDictionaryValueCallBacks);
			if (!item)
				abort();
			CFArrayAppendValue(items, item);
			CFRelease(item);
		}
		if (title)
			CFRelease(title);
		if (enabled)
			CFRelease(enabled);
	}
done:
	if (children)
		CFRelease(children);
	if (bar)
		CFRelease(bar);
	return items;
}

static void
release(struct mak4_menu_query *query)
{
	if (--query->references)
		return;
	Block_release(query->finished);
	free(query);
}

struct mak4_menu_query *
mak4_menu_query_start(pid_t pid, mak4_menu_attribute attribute,
    void (^finished)(CFArrayRef))
{
	struct mak4_menu_query *query;

	if (!(query = calloc(1, sizeof(*query))))
		abort();
	query->references = 2;
	query->finished = Block_copy(finished);
	dispatch_async(dispatch_get_global_queue(
	    QOS_CLASS_USER_INTERACTIVE, 0), ^{
		AXUIElementRef app;
		CFArrayRef items;

		app = AXUIElementCreateApplication(pid);
		AXUIElementSetMessagingTimeout(app, .5);
		items = mak4_menu_query_items(app, attribute);
		CFRelease(app);
		dispatch_async(dispatch_get_main_queue(), ^{
			if (!query->stopped)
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
	if (!query || query->stopped)
		return;
	query->stopped = 1;
	release(query);
}
