#ifndef MAK4_PANEL_READY_H
#define MAK4_PANEL_READY_H

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

/* Transport registration permits setup; final readiness permits success. */
static inline void
mak4_panel_acknowledge(char byte, int final)
{
	const char *value;
	ssize_t count;

	if (!(value = getenv("MAK4_PANEL_READY_FD")))
		return;
	if (value[0] != '3' || value[1] != '\0') {
		fputs("panel readiness: invalid descriptor\n", stderr);
		exit(1);
	}
	if (final)
		unsetenv("MAK4_PANEL_READY_FD");
	do {
		count = write(3, &byte, 1);
	} while (count < 0 && errno == EINTR);
	if (final)
		close(3);
	if (count != 1) {
		fputs("panel readiness: acknowledgement failed\n", stderr);
		exit(1);
	}
}

static inline void
mak4_panel_serving(void)
{
	mak4_panel_acknowledge('S', 0);
}

static inline void
mak4_panel_ready(void)
{
	mak4_panel_acknowledge('R', 1);
}

#endif
