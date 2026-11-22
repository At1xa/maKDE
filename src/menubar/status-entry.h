#ifndef MAK4_STATUS_ENTRY_H
#define MAK4_STATUS_ENTRY_H

/*
 * Requires CoreGraphics, IOSurface, stddef.h, stdint.h, objc/message.h,
 * objc/runtime.h, objc.h and status-canvas.h.
 *
 * A hosted status item. The entry owns its object fields (released when it
 * deallocates; replace them with mak4_status_entry_assign) and holds the
 * application's item weakly.
 */
struct Mak4StatusEntry {
	OBJ(NSWindow) original;
	uint64_t identity, sequence;
	BOOL lifecycle;
	OBJ(NSView) root;
	OBJ(NSString) scene;
	OBJ(NSArray) replicas;
	const char *applet;
	OBJ(NSView) placeholder;
	OBJ(NSView) nativeParent;
	OBJ(NSArray) nativeConstraints;
	BOOL savedTranslates;
	OBJ(NSButton) button;
	void *item; /* weak NSStatusItem: the application owns it */
	Class buttonClass, proxy, cellClass, cellProxy;
	CGRect savedFrame, savedButtonFrame;
	unsigned long savedMask;
	BOOL savedPosts;
	OBJ(NSPanel) host;
	OBJ(NSView) container;
	OBJ(NSMutableArray) observers;
	CGRect native, panelSlot;
	CGFloat popupEdge, popupSpacing;
	uint32_t context;
	OBJ(CALayer) active;
	BOOL hovered, open, nativeInput, slotVisible;
	BOOL raster, dirty, pixelBound, retired, panelDrawn;
	OBJ(NSLayoutConstraint) buttonHeight;
	OBJ(NSAppearance) savedAppearance;
	BOOL highlighted;
	uint8_t pressedButton;
	CGSize rendered, cell;
	CGPoint drawnOrigin;
	IOSurfaceRef pixels;
	/* The frame pixels replaced, until the receiver acknowledges it let go
	 * (remote-pixels-released); then the canvas writes it again. */
	IOSurfaceRef released;
	struct Mak4StatusCanvas canvas;
	CGFloat pixelScale, slotScale;
	unsigned long renders, publishes;
};

#ifdef __cplusplus
extern "C" {
#endif

extern ptrdiff_t mak4_status_entry_offset;
/* An entry, autoreleased. */
id mak4_status_entry_create(void);
uint64_t mak4_status_entry_sequence(id entry);
/* The data pointer is borrowed for the lifetime of its entry. */
static inline struct Mak4StatusEntry *
mak4_status_entry_data(OBJ(NSObject) entry)
{
	return (struct Mak4StatusEntry *)((char *)PTR(entry) +
	    mak4_status_entry_offset);
}
/* The item, autoreleased, or 0 once the application released it. */
id mak4_status_entry_item(const struct Mak4StatusEntry *data);
void mak4_status_entry_set_item(struct Mak4StatusEntry *data, id item);
/* Replaces an owned object field. */
void mak4_status_entry_assign(void *field, id value);
/* Call after callbacks and autorelease pools drain.
 * Zero means entries remain. */
int mak4_status_entry_clear(void);

#ifdef __cplusplus
}
#endif
#endif
