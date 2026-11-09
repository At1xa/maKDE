#ifndef MAK4_SERVER_MENU_STATUS_H
#define MAK4_SERVER_MENU_STATUS_H

/* Requires stddef.h, stdint.h and menu-status.h. */
#ifdef __cplusplus
extern "C" {
#endif
struct mak4_menu_status *mak4_server_menu_status_state(void);
int mak4_server_menu_status_installed(void);
const char *mak4_server_menu_status_install(
    void (*patch)(uint32_t *, const uint32_t *, size_t),
    const float background[3]);
const char *mak4_server_menu_status_remove(
    void (*patch)(uint32_t *, const uint32_t *, size_t));
#ifdef __cplusplus
}
#endif

#endif
