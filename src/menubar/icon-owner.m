#import <AppKit/AppKit.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <string.h>

#include "icon-owner.h"
#include "status-contract.h"

static NSMapTable *owners;
static id observer;
static void (*listener)(void);
static unsigned generation;

void
mak4_icon_owner_watch(void (*changed)(void))
{
	unsigned current;

	if (listener == changed)
		return;
	current = ++generation;
	if (observer) {
		[NSNotificationCenter.defaultCenter removeObserver:observer];
		observer = nil;
	}
	listener = changed;
	if (!changed)
		return;
	observer = [NSNotificationCenter.defaultCenter
	    addObserverForName:@"org.mak4.status-items.changed"
	                object:nil
	                 queue:NSOperationQueue.mainQueue
	            usingBlock:^(NSNotification *note) {
		      (void)note;
		      if (current == generation && listener)
			      listener();
	            }];
}

id
mak4_icon_owner_find(const char *autosave)
{
	const uint32_t words[] = {0xf9400400, 0xd65f03c0};
	Method method;
	NSHashTable *items;
	Class replicant;
	const void *code;

	if (!autosave || !mak4_status_contract())
		return nil;
	method = class_getInstanceMethod(NSStatusBar.class,
	                                 sel_registerName("_statusItems"));
	if (!method || strcmp(method_getTypeEncoding(method), "@16@0:8"))
		return nil;
	code = ptrauth_strip((void *)method_getImplementation(method),
	                     ptrauth_key_function_pointer);
	if (memcmp(code, words, sizeof(words)))
		return nil;
	items = ((id(*)(id, SEL))objc_msgSend)(
	    NSStatusBar.systemStatusBar, sel_registerName("_statusItems"));
	replicant = objc_getClass("NSStatusItemReplicant");
	for (NSStatusItem *item in items.allObjects)
		if (![item isKindOfClass:replicant] &&
		    [item.autosaveName isEqualToString:@(autosave)])
			return item;
	return nil;
}

id
mak4_icon_owner_get(unsigned kind)
{
	return [owners objectForKey:@(kind)];
}

void
mak4_icon_owner_set(unsigned kind, id item)
{
	if (!owners)
		owners = [NSMapTable strongToWeakObjectsMapTable];
	if (item)
		[owners setObject:item forKey:@(kind)];
	else
		[owners removeObjectForKey:@(kind)];
}

static NSView *
hosting(NSView *view, unsigned depth)
{
	NSView *found;

	if (!view)
		return nil;
	if (strstr(object_getClassName(view), "NSHostingView"))
		return view;
	if (depth >= 4)
		return nil;
	for (NSView *child in view.subviews)
		if ((found = hosting(child, depth + 1)))
			return found;
	return nil;
}

id
mak4_icon_owner_host(id item)
{
	NSView *view, *found;

	view = ((id(*)(id, SEL))objc_msgSend)(item, sel_registerName("view"));
	view = view ?: [item button];
	if ((found = hosting(view, 0)))
		return found;
	for (; view; view = view.superview)
		if ([NSStringFromClass(view.class)
		        isEqual:@"NSStatusBarContentView"])
			return hosting(view, 0);
	return nil;
}

int
mak4_icon_owner_attached(unsigned kind, id object)
{
	NSStatusItem *item = mak4_icon_owner_get(kind);
	NSView *overlay = object;
	NSWindow *window, *native;

	if (!item || !overlay ||
	    ((id(*)(id, SEL))objc_msgSend)(item, sel_registerName("view")) !=
	        overlay)
		return 0;
	window = overlay.window;
	if (!window)
		return [objc_getAssociatedObject(
		    overlay, sel_registerName("mak4WindowlessTray"))
		    boolValue];
	native =
	    ((id(*)(id, SEL))objc_msgSend)(item, sel_registerName("_window"));
	return window == native ||
	       [window.identifier isEqualToString:@"mak4.status-preview"];
}

double
mak4_icon_owner_scale(unsigned kind)
{
	id item = mak4_icon_owner_get(kind);
	NSWindow *window;
	double scale;

	window =
	    ((id(*)(id, SEL))objc_msgSend)(item, sel_registerName("_window"));
	scale = window.backingScaleFactor;
	if (!(scale > 0))
		scale = NSScreen.mainScreen.backingScaleFactor;
	return scale > 0 ? scale : 1;
}
