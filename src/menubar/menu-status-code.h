#ifndef MAK4_MENU_STATUS_CODE_H
#define MAK4_MENU_STATUS_CODE_H

/* Requires stddef.h, stdint.h and menu-status.h. */
#ifdef __cplusplus
extern "C" {
#endif
int mak4_menu_status_hooked(const uint32_t *site);
int mak4_menu_status_hook_owns(const uint32_t *site);
const char *mak4_menu_status_hook(uint32_t *site,
    const uint32_t original[4], struct mak4_menu_status *state,
    void (*patch)(uint32_t *, const uint32_t *, size_t));
#ifdef __cplusplus
}
#endif

#endif
