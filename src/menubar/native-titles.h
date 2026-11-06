#ifndef MAK4_NATIVE_TITLES_H
#define MAK4_NATIVE_TITLES_H

/* Requires objc/runtime.h. Main thread only. */
#ifdef __cplusplus
extern "C" {
#endif
int mak4_native_titles_admitted(int producer_may_be_hooked);
int mak4_native_titles_start(void);
void mak4_native_titles_retire(id host);
void mak4_native_titles_restore(void);
unsigned long mak4_native_titles_windows(void);
int mak4_native_titles_active(void);
unsigned long mak4_native_titles_blocked(void);
unsigned long mak4_native_titles_publications(void);
unsigned long mak4_native_titles_retired(void);
#ifdef __cplusplus
}
#endif
#endif
