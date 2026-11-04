#ifndef MAK4_MENU_MODEL_H
#define MAK4_MENU_MODEL_H

/* Requires AppKit, CoreText and stddef.h.
 * Models are immutable after creation. */
struct Mak4MenuEntry {
	__strong NSMenuItem *item;
	__strong id source;
	__strong NSString *title;
	CTLineRef line, highlightedLine;
	NSRect rect;
	double ascent, descent;
};

struct Mak4MenuModel {
	struct Mak4MenuEntry *entries;
	NSUInteger count;
};

#ifdef __cplusplus
extern "C" {
#endif

NSObject *mak4_menu_model_create(NSArray<NSMenuItem *> *items,
    id (*source)(NSMenuItem *item, int first), NSFont *font,
    NSColor *foreground, NSColor *highlight, double start, double height);
extern ptrdiff_t mak4_menu_model_offset;
static inline const struct Mak4MenuModel *
mak4_menu_model_data(__unsafe_unretained NSObject *model)
{
	return (const struct Mak4MenuModel *)((char *)(__bridge void *)model +
	    mak4_menu_model_offset);
}

static inline NSUInteger
mak4_menu_model_count(__unsafe_unretained NSObject *model)
{
	return model ? mak4_menu_model_data(model)->count : 0;
}

static inline const struct Mak4MenuEntry *
mak4_menu_model_entry(__unsafe_unretained NSObject *model, NSUInteger index)
{
	return index < mak4_menu_model_count(model) ?
	    &mak4_menu_model_data(model)->entries[index] : NULL;
}
double mak4_menu_model_end(NSObject *model, double fallback);
/* Call after callbacks and autorelease pools drain.
 * Zero means models remain. */
int mak4_menu_model_clear(void);

#ifdef __cplusplus
}
#endif
#endif
