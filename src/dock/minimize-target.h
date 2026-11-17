/* Requires stdint.h and CoreGraphics/CoreGraphics.h. */
#ifndef MAK4_MINIMIZE_TARGET_H
#define MAK4_MINIMIZE_TARGET_H
struct Mak4MinimizeTarget {
	uint32_t psn[2];
	CGRect icon, screen;
};
#ifdef __cplusplus
extern "C" {
#endif
int mak4_minimize_start(const char **error);
int mak4_minimize_stop(void);
int mak4_minimize_active(void);
unsigned mak4_minimize_pending(void);
unsigned mak4_minimize_service(void);
const char *mak4_minimize_status(void);
#ifdef MAK4_MINIMIZE_PROBE
int mak4_minimize_probe_start(const char **error);
void mak4_minimize_probe_snapshot(CFDataRef data);
#endif
#ifdef __cplusplus
}
#endif
#endif
