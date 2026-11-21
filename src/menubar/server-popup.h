/* WindowServer popup-menu anchor hook. Requires stddef.h and stdint.h. */
const char *mkd_server_popup_verify(const uint32_t *stxt, size_t scnt);
const char *mkd_server_popup_install(const uint32_t *stxt, size_t scnt);
const char *mkd_server_popup_restore(void);
int mkd_server_popup_installed(void);
int mkd_server_popup_any_installed(void);
void mkd_server_popup_destroy(void);
