/* Requests to the CFMessagePort a loaded runtime opened (port.hpp). */
#ifndef MAK4_DOCK_CALL_H
#define MAK4_DOCK_CALL_H

#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* NULL when no runtime has the port open. */
CFMessagePortRef mak4_dock_port(const char *name);
/*
 * Sends the NUL-joined arguments and writes the reply text to out (or drops
 * it when out is NULL). Returns 0, 1 on failure or 3 for an invalid port.
 */
int mak4_dock_send(CFMessagePortRef port, int argc, char *const *argv,
    FILE *out);

#ifdef __cplusplus
}
#endif
#endif
