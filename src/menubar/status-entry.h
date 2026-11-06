#ifndef MAK4_STATUS_ENTRY_H
#define MAK4_STATUS_ENTRY_H

/* Requires AppKit, IOSurface, stddef.h, stdint.h and status-canvas.h. */
struct Mak4StatusEntry {
	__strong NSWindow *original;
	uint64_t identity, sequence;
	BOOL lifecycle;
	__strong NSView *root, *placeholder, *nativeParent;
	__strong NSArray<NSLayoutConstraint *> *nativeConstraints;
	BOOL savedTranslates;
	__strong NSButton *button;
	/* The application owns the item. */
	__weak NSStatusItem *item;
	Class buttonClass, proxy, cellClass, cellProxy;
	NSRect savedFrame, savedButtonFrame;
	NSAutoresizingMaskOptions savedMask;
	BOOL savedPosts;
	__strong NSPanel *host;
	__strong NSView *container;
	__strong NSMutableArray *observers;
	NSRect native, panelSlot;
	CGFloat popupEdge, popupSpacing;
	uint32_t context;
	__strong CALayer *active;
	BOOL hovered, open, nativeInput, slotVisible;
	BOOL raster, dirty, pixelBound, retired, panelDrawn;
	__strong NSLayoutConstraint *buttonHeight;
	__strong NSAppearance *savedAppearance;
	BOOL highlighted;
	uint8_t pressedButton;
	NSSize rendered, cell;
	NSPoint drawnOrigin;
	IOSurfaceRef pixels;
	struct Mak4StatusCanvas canvas;
	CGFloat pixelScale, slotScale;
	unsigned long renders, publishes;
};

#ifdef __cplusplus
extern "C" {
#endif

extern ptrdiff_t mak4_status_entry_offset;
NSObject *mak4_status_entry_create(void);
uint64_t mak4_status_entry_sequence(NSObject *entry);
/* The data pointer is borrowed for the lifetime of its entry. */
static inline struct Mak4StatusEntry *
mak4_status_entry_data(__unsafe_unretained NSObject *entry)
{
	return (struct Mak4StatusEntry *)((char *)(__bridge void *)entry +
	    mak4_status_entry_offset);
}
/* Call after callbacks and autorelease pools drain.
 * Zero means entries remain. */
int mak4_status_entry_clear(void);

#ifdef __cplusplus
}
#endif
#endif
