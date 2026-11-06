#ifndef MAK4_MENU_ACCESSIBILITY_H
#define MAK4_MENU_ACCESSIBILITY_H

/* Requires CoreGraphics, dispatch, objc/runtime.h and objc.h. All calls run
 * on the main thread. */
struct Mak4MenuAXGeometry {
	CGRect rect, slot;
	int remote;
};

struct Mak4MenuAXCalls {
	ARG(NSString) (*label)(ARG(NSView) view, long index);
	int (*enabled)(ARG(NSView) view, long index);
	int (*selected)(ARG(NSView) view, long index);
	int (*active)(ARG(NSView) view);
	int (*geometry)(ARG(NSView) view, long index,
	    struct Mak4MenuAXGeometry *geometry);
	void (*open)(ARG(NSView) view, long index);
	int (*cancel)(ARG(NSView) view, long index);
};

struct Mak4MenuAXModel {
	const void *context;
	unsigned long count;
	id (*identity)(const void *context, unsigned long index);
};

#ifdef __cplusplus
extern "C" {
#endif

/* The callback table outlives its elements. Views are held weakly. Created
 * elements and updated arrays are autoreleased. */
id mak4_menu_ax_create(id view, long index,
    const struct Mak4MenuAXCalls *calls);
void mak4_menu_ax_bind(id element, id view, long index);
id mak4_menu_ax_update(id view, id elements,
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
