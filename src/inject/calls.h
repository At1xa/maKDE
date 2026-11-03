/*
 * Requires dispatch/dispatch.h.
 *
 * The image's hook calls, one dispatch group for the whole image: every
 * function an owner reaches through a hook enters it for the length of the
 * call, so an unload (unload.h) waits for calls under way.
 */
#ifndef MAK4_INJECT_CALLS_H
#define MAK4_INJECT_CALLS_H

#ifdef __cplusplus
extern "C" {
#endif
dispatch_group_t mak4_calls(void);
#ifdef __cplusplus
}
#endif

#endif
