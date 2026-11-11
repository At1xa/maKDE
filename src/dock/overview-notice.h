#ifndef MAK4_OVERVIEW_NOTICE_H
#define MAK4_OVERVIEW_NOTICE_H

#ifdef __cplusplus
extern "C" {
#endif

/* State: RGB8, active, enabled, then the producing Dock PID. */
#define MAK4_OVERVIEW_ACTIVE (1ULL << 24)
#define MAK4_OVERVIEW_ENABLED (1ULL << 25)
void mak4_overview_notice_name(char *name, unsigned long size);
int mak4_overview_notice_install(double r, double g, double b);
void mak4_overview_notice_set_active(int active);
void mak4_overview_notice_remove(void);
int mak4_overview_notice_hooked(void);

#ifdef __cplusplus
}
#endif
#endif
