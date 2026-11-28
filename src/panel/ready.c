#include <dispatch/dispatch.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "ready.h"

static int scheduled, final_pending, held, dock_pending;

static void acknowledge(char byte, int final) {
	const char *v = getenv("MAK4_PANEL_READY_FD");
	ssize_t n;
	if (!v) return;
	if (v[0] != '3' || v[1] != '\0') { fputs("panel readiness: invalid descriptor\n", stderr); exit(1); }
	if (final) unsetenv("MAK4_PANEL_READY_FD");
	do { n = write(3, &byte, 1); } while (n < 0 && errno == EINTR);
	if (final) close(3);
	if (n != 1) { fputs("panel readiness: acknowledgement failed\n", stderr); exit(1); }
}

void mak4_panel_serving(void) { acknowledge('S', 0); }
void mak4_panel_ready_hold(void) { held++; }
void mak4_panel_ready_dock(int p) { dock_pending = p; if (!p && final_pending) mak4_panel_ready(); }
void mak4_panel_ready_release(void) { if (held > 0) held--; if (!held && final_pending) mak4_panel_ready(); }

void mak4_panel_serving_schedule(void) {
	if (scheduled) return;
	scheduled = 1;
	dispatch_async(dispatch_get_main_queue(), ^{
		scheduled = 0; mak4_panel_serving();
		if (final_pending) { final_pending = 0; mak4_panel_ready(); }
	});
}

void mak4_panel_ready(void) {
	if (scheduled || held || dock_pending) { final_pending = 1; return; }
	final_pending = 0; acknowledge('R', 1);
}
