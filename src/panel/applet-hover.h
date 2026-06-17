#ifndef MAK4_APPLET_HOVER_H
#define MAK4_APPLET_HOVER_H

/* Requires objc/runtime.h.
 *
 * StatusNotifierItem.qml binds Icon.active to containsMouse. The same effect
 * applies to the global-menu foreground, with no selection box. */
#ifdef __cplusplus
extern "C" {
#endif

/* The hovered colour of an NSColor, autoreleased, or color itself. */
id mak4_applet_hover_foreground(id color);

#ifdef __cplusplus
}
#endif
#endif
