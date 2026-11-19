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
/*
 * Like mkd_dock_send with explicit timeouts and an output buffer instead of a
 * FILE*. Writes the reply body (skipping the leading status byte) into rep
 * (NUL-terminated) and sets *status_out to the runtime's status byte (0 or 1).
 * Returns 0 on reply, 3 for an invalid port, or 1 on other transport error.
 */
int mkd_dock_send_buf(CFMessagePortRef port, int argc,
    const char *const *argv, double send_to, double recv_to, char *rep,
    size_t rep_cap, int *status_out);

#endif
