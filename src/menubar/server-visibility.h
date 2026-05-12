#ifndef MAK4_SERVER_VISIBILITY_H
#define MAK4_SERVER_VISIBILITY_H

/* Requires stddef.h, stdint.h and menu-visibility.h. */
#ifdef __cplusplus
extern "C" {
#endif
struct mak4_menu_visibility *mak4_server_visibility_state(void);
int mak4_server_visibility_installed(void);
const char *mak4_server_visibility_install(
    void (*patch)(uint32_t *, const uint32_t *, size_t));
const char *mak4_server_visibility_remove(
    void (*patch)(uint32_t *, const uint32_t *, size_t));
#ifdef __cplusplus
}
#endif

#endif
