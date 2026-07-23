#ifndef MAK4_STATUS_REGISTRATION_H
#define MAK4_STATUS_REGISTRATION_H

/* Requires AppKit/AppKit.h. */

#ifdef __cplusplus
extern "C" {
#endif
/* Nonzero once the AppKit contract below is admitted and answered. */
int mak4_status_registration_hook(void);
void mak4_status_registration_unhook(void);
/* Leave WindowServer's system status bar: the item and its replicants. */
int mak4_status_registration_retire(NSStatusItem *item);
/* Register it again, as AppKit had it. */
void mak4_status_registration_restore(NSStatusItem *item);
void mak4_status_registration_closed(NSWindow *window, NSStatusItem *item);
#ifdef __cplusplus
}
#endif
#endif
