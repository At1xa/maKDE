#ifndef MAK4_SERVER_COMPANIONS_H
#define MAK4_SERVER_COMPANIONS_H

/* Requires stddef.h, stdint.h, CGRect, companion-trace.h, companions.h,
 * reveal-notice.h. */
#ifdef __cplusplus
extern "C" {
#endif
struct mak4_companions *mak4_server_companions_state(void);
struct mak4_reveal_notices *mak4_server_companions_reveals(void);
unsigned mak4_server_companions_entries(void);
unsigned mak4_server_companions_null_spaces(void);
void mak4_server_companions_set_place(void (*place)(void *, unsigned, double));
int mak4_server_companions_installed(void);
const char *mak4_server_companions_install(
    void (*patch)(uint32_t *, const uint32_t *, size_t), double height);
const char *mak4_server_companions_remove(
    void (*patch)(uint32_t *, const uint32_t *, size_t));
#ifdef __cplusplus
}
#endif

#endif
