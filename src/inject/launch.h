/* Requires sys/types.h. */
#ifndef MAK4_INJECT_LAUNCH_H
#define MAK4_INJECT_LAUNCH_H

/*
 * Waits up to TIMEOUT milliseconds for a process named NAME other than OLD to
 * start and for its libSystem to finish initializing, the earliest point a
 * native load can run, before the application's main code. Returns its pid,
 * or -1 with *ERROR saying why.
 */
pid_t mak4_launch_wait(const char *name, pid_t old, int timeout,
    const char **error);
#endif
