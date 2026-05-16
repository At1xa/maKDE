#ifndef MAK4_MENU_VIEW_H
#define MAK4_MENU_VIEW_H

/* Requires CoreGraphics, stddef.h, stdint.h, objc/runtime.h, objc.h and
 * menu-accessibility.h. */
struct Mak4MenuViewCalls {
	void (*changed)(void);
	void (*observer)(int delta);
	void (*drawclock)(CGContextRef context, CGRect bounds, CGRect dirty);
	int (*selected)(ARG(NSView) view, long index);
	int (*active)(ARG(NSView) view);
	CGRect (*slot)(ARG(NSView) view);
	void (*press)(ARG(NSView) view, long index, double timestamp);
	void (*open)(ARG(NSView) view, long index);
};

/* The view owns entries and elements. */
struct Mak4MenuView {
	OBJ(NSObject) entries;
	OBJ(NSArray) elements;
	CGRect screenFrame;
	uint32_t source;
	BOOL remote, attached;
	long hovered;
	const struct Mak4MenuViewCalls *calls;
	const struct Mak4MenuAXCalls *ax;
};

#ifdef __OBJC__
@interface NSView (Mak4MenuViewAPI)
- (void)adopt:(NSObject *)model;
- (void)detach;
- (void)invoke:(NSUInteger)index;
- (void)openIndex:(NSInteger)index;
- (NSInteger)indexAt:(NSPoint)point;
- (NSInteger)indexAtScreenPoint:(NSPoint)point;
@property(nonatomic) NSInteger hovered;
@end
#endif

#ifdef __cplusplus
extern "C" {
#endif

extern ptrdiff_t mak4_menu_view_offset;
static inline struct Mak4MenuView *
mak4_menu_view_data(OBJ(NSView) view)
{
	return (struct Mak4MenuView *)((char *)PTR(view) +
	    mak4_menu_view_offset);
}
/* Autoreleased. */
id mak4_menu_view_create(CGRect frame,
    const struct Mak4MenuViewCalls *calls, const struct Mak4MenuAXCalls *ax);
int mak4_menu_view_managed(id view);
/* Call after callbacks and autorelease pools drain.
 * Zero means views remain. */
int mak4_menu_view_clear(void);

#ifdef __cplusplus
}
#endif
#endif
