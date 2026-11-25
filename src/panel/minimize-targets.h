/* Requires CoreFoundation/CoreFoundation.h. */
#ifndef MAK4_MINIMIZE_TARGETS_H
#define MAK4_MINIMIZE_TARGETS_H
CFDataRef mak4_minimize_targets(void *host) CF_RETURNS_RETAINED;
void mak4_minimize_publish(void *host);
void mak4_minimize_publish_stop(void);
#endif
