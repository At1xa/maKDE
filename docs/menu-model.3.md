# menu-model(3)

Immutable menu titles, text lines and geometry.

## Synopsis

`NSObject *mak4_menu_model_create(NSArray *items, id (*source)(NSMenuItem *, int), NSFont *font, NSColor *foreground, NSColor *highlight, double start, double height);`

`NSUInteger mak4_menu_model_count(NSObject *model);`

`const struct Mak4MenuEntry *mak4_menu_model_entry(NSObject *model, NSUInteger index);`

`double mak4_menu_model_end(NSObject *model, double fallback);`

`int mak4_menu_model_clear(void);`

## Description

The module builds immutable menu text and geometry in an owned array.
A dynamic NSObject owns the array and its CoreText lines.
Views and popup tracking retain that object while reading entries.
Creation and class disposal run on the main thread.

`mak4_menu_model_create()` skips hidden items.
The source callback returns each visible item's text and receives a true second
argument for the first item in the supplied array.
The model retains the original item and source text.
The label is the plain string used to build the text lines.

Panel font and foreground replace the owner's attributed styling, including
baseline offsets that could move the panel text.
Each entry owns ordinary and highlighted CoreText lines.
The item rectangle adds six points on each side of the text width rounded up and
advances from *start* with no extra column spacing.
Every rectangle uses *height*.

Text lines, labels and rectangles stay unchanged when the original menu mutates.
Enabled state remains on the original menu item and can change independently.
A replacement model prepares new entries without modifying the current model.

`mak4_menu_model_count()` and `mak4_menu_model_entry()` are inline C accessors.
The entry pointer is borrowed for the lifetime of the model.
Callers must keep the model alive across callbacks that can replace menu data.
Popup tracking uses an explicit lifetime guard for that scope.

Destruction releases every retained object and CoreText line before freeing
the array.
Independent references to a text line remain valid after model destruction.

`mak4_menu_model_clear()` disposes the class after all models have gone.
Call after callbacks and autorelease pools have drained.
Retained models delay disposal until a later call.

## Return Values

`mak4_menu_model_create()` returns a new model, or nil on class, array, object or
text-line allocation failure.
Cocoa construction and the source callback can raise exceptions.

`mak4_menu_model_count()` returns zero for a nil model.

`mak4_menu_model_entry()` returns NULL for an absent model or an invalid index.

`mak4_menu_model_end()` returns the final rectangle's right edge, or *fallback*
for an empty or absent model.

`mak4_menu_model_clear()` returns zero while models remain and one after
disposal, including repeated calls without a registered class.

## Files

- `src/menubar/menu-model.m`: Model construction and ownership.

- `src/menubar/menu-model.h`: Entry structure and inline accessors.

- `tests/menu-model.m`: Geometry, hidden items, panel styling, immutable text and retained line lifetime.

## See Also

- [Menu accessibility](menu-accessibility.3)
- [popup menus](popup-menu.3)
