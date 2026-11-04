#ifndef MAK4_MENU_VIEW_H
#define MAK4_MENU_VIEW_H

/* Requires AppKit, CoreGraphics, stddef.h, stdint.h
 * and menu-accessibility.h. */
struct Mak4MenuViewCalls {
	void (*changed)(void);
	void (*observer)(int delta);
	void (*drawclock)(CGContextRef context, NSRect bounds, NSRect dirty);
	int (*selected)(NSView *view, NSInteger index);
	int (*active)(NSView *view);
	NSRect (*slot)(NSView *view);
	void (*press)(NSView *view, NSInteger index, double timestamp);
	void (*open)(NSView *view, NSInteger index);
};

struct Mak4MenuView {
	__strong NSObject *entries;
	__strong NSArray *elements;
	NSRect screenFrame;
	uint32_t source;
	BOOL remote, attached;
	NSInteger hovered;
	const struct Mak4MenuViewCalls *calls;
	const struct Mak4MenuAXCalls *ax;
};

@interface NSView (Mak4MenuViewAPI)
- (void)adopt:(NSObject *)model;
- (void)detach;
- (void)invoke:(NSUInteger)index;
- (void)openIndex:(NSInteger)index;
- (NSInteger)indexAt:(NSPoint)point;
- (NSInteger)indexAtScreenPoint:(NSPoint)point;
@property(nonatomic) NSInteger hovered;
@end

#ifdef __cplusplus
extern "C" {
#endif

extern ptrdiff_t mak4_menu_view_offset;
static inline struct Mak4MenuView *
mak4_menu_view_data(__unsafe_unretained NSView *view)
{
	return (struct Mak4MenuView *)((char *)(__bridge void *)view +
	    mak4_menu_view_offset);
}
NSView *mak4_menu_view_create(NSRect frame,
    const struct Mak4MenuViewCalls *calls, const struct Mak4MenuAXCalls *ax);
int mak4_menu_view_managed(NSView *view);
/* Call after callbacks and autorelease pools drain.
 * Zero means views remain. */
int mak4_menu_view_clear(void);

#ifdef __cplusplus
}
#endif
#endif
