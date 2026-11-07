#ifndef MAK4_OWNER_RECORD_H
#define MAK4_OWNER_RECORD_H

#ifdef __cplusplus
extern "C" {
#endif
/* 1 current owner, 0 absent or another process lifetime, -1 read failure. */
int mak4_owner_record(const char *directory, int pid);
int mak4_owner_menu_fallback(const char *directory, int pid);
#ifdef __cplusplus
}
#endif

#endif
