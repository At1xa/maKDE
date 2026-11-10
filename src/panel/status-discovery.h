#ifndef MAK4_STATUS_DISCOVERY_H
#define MAK4_STATUS_DISCOVERY_H

#include <CoreFoundation/CoreFoundation.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Returns a retained set of CFNumber PIDs. Call outside the UI thread. */
CFSetRef mak4_status_discover(void);

#ifdef __cplusplus
}
#endif
#endif
