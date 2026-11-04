#ifndef MAK4_MENU_ACCESSIBILITY_H
#define MAK4_MENU_ACCESSIBILITY_H

/* Requires AppKit and dispatch. All calls run on the main thread. */
struct Mak4MenuAXGeometry {
	NSRect rect, slot;
	int remote;
};

struct Mak4MenuAXCalls {
	NSString *(*label)(NSView *view, NSInteger index);
	int (*enabled)(NSView *view, NSInteger index);
	int (*selected)(NSView *view, NSInteger index);
	int (*active)(NSView *view);
	int (*geometry)(NSView *view, NSInteger index,
	    struct Mak4MenuAXGeometry *geometry);
	void (*open)(NSView *view, NSInteger index);
	int (*cancel)(NSView *view, NSInteger index);
};

struct Mak4MenuAXModel {
	const void *context;
	NSUInteger count;
	id (*identity)(const void *context, NSUInteger index);
};

#ifdef __cplusplus
extern "C" {
#endif

/* The callback table outlives its elements. Views are held weakly. */
NSAccessibilityElement *mak4_menu_ax_create(NSView *view, NSInteger index,
    const struct Mak4MenuAXCalls *calls);
void mak4_menu_ax_bind(NSAccessibilityElement *element, NSView *view,
    NSInteger index);
NSArray *mak4_menu_ax_update(NSView *view, NSArray *elements,
    const struct Mak4MenuAXModel *before, const struct Mak4MenuAXModel *after,
    const struct Mak4MenuAXCalls *calls);
void mak4_menu_defer(dispatch_block_t block);
/* Call after callbacks and autorelease pools drain.
 * Zero means items remain. */
int mak4_menu_ax_clear(void);

#ifdef __cplusplus
}
#endif
#endif
