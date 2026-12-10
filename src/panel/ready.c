#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "ready.h"

#define IF(c, a) ((c) ? (void)(a) : (void)0)
#define FAIL(m) (fputs("panel readiness: " m "\n", stderr), exit(1))
#define FN(n, a, b) \
        void n a    \
        {           \
                b   \
        }
static int pend, held, dock;

static void
ack(char b, int fin)
{
	const char *v = getenv("MAK4_PANEL_READY_FD");
	ssize_t n;
	if (!v)
		return;
	IF(v[0] != '3' || v[1], FAIL("invalid descriptor"));
	IF(fin, unsetenv("MAK4_PANEL_READY_FD"));
	while ((n = write(3, &b, 1)) < 0 && errno == EINTR)
		;
	IF(fin, close(3)), IF(n != 1, FAIL("acknowledgement failed"));
}
FN(mak4_panel_serving, (void), ack('S', 0);)
FN(mak4_panel_ready_hold, (void), held++;)
FN(mak4_panel_ready_dock, (int p),
   IF(!(dock = p) && pend, mak4_panel_ready());)
FN(mak4_panel_ready_release, (void),
   IF(held > 0 && !--held && pend, mak4_panel_ready());)
FN(mak4_panel_ready, (void),
   held || dock ? (void)(pend = 1) : (pend = 0, ack('R', 1));)
