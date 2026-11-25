#ifndef MAK4_STATUS_DISCOVERY_H
#define MAK4_STATUS_DISCOVERY_H

#include <CoreFoundation/CoreFoundation.h>

/*
 * Returns a retained set of CFNumber PIDs. Call outside the UI thread.
 * hosted: PIDs the panel already hosts, or NULL; they skip the AX probe.
 */
CFSetRef mak4_status_discover(CFSetRef hosted);

#endif
