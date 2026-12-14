/* Requests to the CFMessagePort a loaded runtime opened (port.h). */
#ifndef MKD_DOCK_CALL_H
#define MKD_DOCK_CALL_H

#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>

/* NULL when no runtime has the port open. */
CFMessagePortRef mkd_dock_port(const char *name);
/*
 * Sends the NUL-joined arguments and writes the reply text to out (or drops
 * it when out is NULL). Returns 0, 1 on failure or 3 for an invalid port.
 */
int mkd_dock_send(CFMessagePortRef port, int argc, char *const *argv,
    FILE *out);

#endif
