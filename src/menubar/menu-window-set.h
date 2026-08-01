/* Requires CoreGraphics, stdint.h and size_t. Calls must be serialized. */
#ifndef MAK4_MENU_WINDOW_SET_H
#define MAK4_MENU_WINDOW_SET_H

struct mak4_menu_window_set {
	uint32_t *ids, *scratch;
	size_t count, capacity, scratch_capacity;
	int registered;
};

typedef int (*mak4_menu_window_request)(uint32_t connection,
    const uint32_t *ids, uint32_t count);

#ifdef __cplusplus
extern "C" {
#endif

/* Returns 1 after committing a change, 0 if unchanged, -1 on failure. */
int mak4_menu_windows_refresh(struct mak4_menu_window_set *windows,
    CFArrayRef snapshot, uint32_t connection,
    mak4_menu_window_request request);
int mak4_menu_windows_contains(const struct mak4_menu_window_set *windows,
    uint32_t window);
/* The visible entry is borrowed from snapshot. */
CFDictionaryRef mak4_menu_window_visible(CFArrayRef snapshot, uint32_t window)
    CF_RETURNS_NOT_RETAINED;
void mak4_menu_windows_stop(struct mak4_menu_window_set *windows,
    uint32_t connection, mak4_menu_window_request request);

#ifdef __cplusplus
}
#endif
#endif
