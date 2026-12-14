#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ready.h"

static int pending, holds, dock_pending;

static void
acknowledge(char message)
{
	const char *value = getenv("MAK4_PANEL_READY_FD");
	ssize_t written;

	if (!value)
		return;
	if (strcmp(value, "3")) {
		fputs("panel readiness: invalid descriptor\n", stderr);
		exit(1);
	}
	do {
		written = write(3, &message, 1);
	} while (written < 0 && errno == EINTR);
	if (message == 'R') {
		unsetenv("MAK4_PANEL_READY_FD");
		close(3);
	}
	if (written != 1) {
		fputs("panel readiness: acknowledgement failed\n", stderr);
		exit(1);
	}
}

static void
finish_if_ready(void)
{
	if (!pending || holds || dock_pending)
		return;
	pending = 0;
	acknowledge('R');
}

void
mak4_panel_serving(void)
{
	acknowledge('S');
}

void
mak4_panel_ready_hold(void)
{
	holds++;
}

void
mak4_panel_ready_dock(int waiting)
{
	dock_pending = waiting;
	finish_if_ready();
}

void
mak4_panel_ready_release(void)
{
	if (holds)
		holds--;
	finish_if_ready();
}

void
mak4_panel_ready(void)
{
	pending = 1;
	finish_if_ready();
}
