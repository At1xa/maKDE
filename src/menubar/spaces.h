#ifndef MAK4_SPACES_H
#define MAK4_SPACES_H

/*
 * Requires CoreGraphics, stddef.h, stdint.h, objc/runtime.h and objc.h.
 *
 * Native rebuild_one_menu_bar -> managed_space_add_window: ordinary desktop
 * output belongs to its desktop; fullscreen output belongs to the WallSpace.
 * Arrays and dictionaries returned are autoreleased.
 */
struct mak4_space_target {
	OBJ(NSScreen) screen;	/* unowned */
	CGRect frame;		/* the screen's frame */
	uint32_t display;
	uint64_t parent, space;
	int fullscreen;
};

#ifdef __cplusplus
extern "C" {
#endif

/* REA 0x185eac5bc: WindowServer's menu-bar height for a display, or -1. */
int mak4_native_menubar_height(uint32_t display);
/* SLSCopyManagedDisplaySpaces (REA 0x185e263b0), or 0. */
id mak4_native_managed_displays(void);
/* The current Space dictionary of display in displays, or 0. */
id mak4_native_display_space(id displays, uint32_t display);
uint64_t mak4_native_wall_space(id displays, uint32_t display);
/* REA/AppKit 0x18429d628: the display shows a fullscreen Space. */
int mak4_native_fullscreen(uint32_t display);
/* AppKit's _isFrontMenuBarVisible (REA 0x184a82334) active Space. */
uint64_t mak4_native_space(void);
/* _NSFullScreenSpace's tileSpaceID or wallSpaceID on screen, or 0. */
uint64_t mak4_native_fullscreen_space(id screen, const char *getter);
uint32_t mak4_screen_display(id screen);

/* Desktop and fullscreen menu targets of topology (0: the current one).
 * Returns the count, at most capacity filled. */
size_t mak4_space_targets(id topology, struct mak4_space_target *targets,
    size_t capacity);
/* The target's Space is still its display's current one. */
int mak4_space_current(const struct mak4_space_target *target, id topology);
/* "DISPLAY:SPACE" in key, which holds 48 bytes. */
void mak4_space_key(const struct mak4_space_target *target, char *key);
/* Ordered desktop identities; frame and presentation changes are separate. */
int mak4_space_targets_equal(const struct mak4_space_target *a, size_t na,
    const struct mak4_space_target *b, size_t nb);
void mak4_space_binding(id window, struct mak4_space_target *target);
/* Bind an owned client window; zero if assignment is unavailable. */
int mak4_space_bind(id window, const struct mak4_space_target *target);

#ifdef __cplusplus
}
#endif
#endif
