#ifndef MAK4_PANEL_READY_H
#define MAK4_PANEL_READY_H

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

/* A launcher waits for this acknowledgement from the service's event loop. */
static inline void
mak4_panel_ready(void)
{
	const char *value;
	ssize_t count;

	if (!(value = getenv("MAK4_PANEL_READY_FD")))
		return;
	if (value[0] != '3' || value[1] != '\0') {
		fputs("panel readiness: invalid descriptor\n", stderr);
		exit(1);
	}
	unsetenv("MAK4_PANEL_READY_FD");
	do {
		count = write(3, "R", 1);
	} while (count < 0 && errno == EINTR);
	close(3);
	if (count != 1) {
		fputs("panel readiness: acknowledgement failed\n", stderr);
		exit(1);
	}
}

#endif
