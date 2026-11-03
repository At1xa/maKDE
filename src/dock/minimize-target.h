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
int mak4_minimize_start(intptr_t slide, const char **error);
int mak4_minimize_stop(void);
int mak4_minimize_active(void);
void *mak4_minimize_descriptor(CGRect icon);
const char *mak4_minimize_status(void);
#ifdef __cplusplus
}
#endif
#endif
