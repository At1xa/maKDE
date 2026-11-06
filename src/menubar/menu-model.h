#ifndef MAK4_MENU_MODEL_H
#define MAK4_MENU_MODEL_H

/* Requires CoreGraphics, CoreText, stddef.h, objc/runtime.h and objc.h.
 * Models are immutable after creation and own their entries' objects. */
struct Mak4MenuEntry {
	OBJ(NSMenuItem) item;
	OBJ(NSObject) source;
	OBJ(NSString) title;
	CTLineRef line, highlightedLine;
	CGRect rect;
	double ascent, descent;
};

struct Mak4MenuModel {
	struct Mak4MenuEntry *entries;
	unsigned long count;
};

#ifdef __cplusplus
extern "C" {
#endif

id mak4_menu_model_create(id items, id (*source)(OBJ(NSMenuItem) item,
    int first), id font, id foreground, id highlight, double start,
    double height);
extern ptrdiff_t mak4_menu_model_offset;
static inline const struct Mak4MenuModel *
mak4_menu_model_data(OBJ(NSObject) model)
{
	return (const struct Mak4MenuModel *)((char *)PTR(model) +
	    mak4_menu_model_offset);
}

static inline unsigned long
mak4_menu_model_count(OBJ(NSObject) model)
{
	return model ? mak4_menu_model_data(model)->count : 0;
}

static inline const struct Mak4MenuEntry *
mak4_menu_model_entry(OBJ(NSObject) model, unsigned long index)
{
	return index < mak4_menu_model_count(model) ?
	    &mak4_menu_model_data(model)->entries[index] : NULL;
}
double mak4_menu_model_end(OBJ(NSObject) model, double fallback);
/* Call after callbacks and autorelease pools drain.
 * Zero means models remain. */
int mak4_menu_model_clear(void);

#ifdef __cplusplus
}
#endif
#endif
