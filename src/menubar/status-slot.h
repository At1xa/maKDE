#ifndef MAK4_STATUS_SLOT_H
#define MAK4_STATUS_SLOT_H

/* Requires CoreGraphics and objc/runtime.h. Creation and class retirement
 * run on the main thread. */
#ifdef __cplusplus
extern "C" {
#endif

id mak4_status_slot_create(CGRect frame, id button, id content);
/* Call after callbacks and autorelease pools drain. Zero means slots remain. */
int mak4_status_slot_clear(void);

#ifdef __cplusplus
}
#endif
#endif
