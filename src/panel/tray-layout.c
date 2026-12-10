#include <CoreFoundation/CoreFoundation.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../menubar/status-order.h"
#include "../objc.h"
#include "tray-grid.h"
#include "tray-layout.h"

#define G(d, k) mak4_get((d), k)
#define P(d, k, v) mak4_put((d), k, (v))
#define K(v, c) mak4_kind((v), c)
#define C(a) mak4_count(a)
#define A(a, i) mak4_at((a), (i))
#define MN mak4_number
#define ULL(v) MSG(unsigned long long, (v), "unsignedLongLongValue")
#define ISTR(v, s) (K((v), "NSString") && !strcmp(mak4_utf8(v), (s)))
#define DS(v) ((v) ? mak4_utf8(MID((v), "description")) : "(null)")

void
mak4_tray_add_keyboard(id groups, int en)
{
	size_t i, j;
	id s, it, e, g;
	if (!en)
		return;
	for (i = 0; i < C(groups); i++)
		for (s = G(A(groups, i), "surfaces"), j = 0; j < C(s); j++)
			if (K((it = A(s, j)), "NSDictionary") &&
			    ISTR(G(it, "applet"), "keyboard"))
				return;
	e = mak4_dict(), P(e, "window", mak4_integer(0)),
	P(e, "length", mak4_integer(22));
	P(e, "applet", STR("keyboard")),
		P(e, "axLabel", STR("Keyboard Input Sources"));
	P(e, "axEnabled", mak4_boolean(1)),
		P(e, "interactive", mak4_boolean(1));
	g = mak4_dict(), P(g, "pid", mak4_integer(getpid()));
	P(g, "surfaces", MSG1(id, CLS("NSArray"), "arrayWithObject:", id, e));
	mak4_add(groups, g);
}
id
mak4_tray_layout(id groups, int t, double *width)
{
	id items = mak4_arr(), g, s, it, e, pid, win, given, pos, seq;
	struct Mak4StatusOrder *keys;
	struct TrayGridItem *cells;
	size_t n, i, gi, si, exp = SIZE_MAX;
	char kb[128];
	for (*width = 0, gi = 0; gi < C(groups); gi++)
		for (g = A(groups, gi), s = G(g, "surfaces"),
		    pid = G(g, "pid"), si = 0;
		     si < C(s); si++)
			if (K((it = A(s, si)), "NSDictionary") &&
			    K(G(it, "length"), "NSNumber"))
				e = MID(it, "mutableCopy"),
				win = G(it, "window"),
				pid ? (P(e, "pid", pid), 0) : 0,
				snprintf(kb, 128, "tray/%s/%s", DS(pid),
				         DS(win)),
				P(e, "key", STR(kb)), mak4_add(items, e),
				CFRelease(e);
	if (!(n = C(items)))
		return items;
	if (!(keys = calloc(n, sizeof(*keys))) ||
	    !(cells = calloc(n, sizeof(*cells))))
		abort();
	for (given = MID(items, "copy"), i = 0; i < n; i++)
		it = A(given, i), pos = G(it, "position"),
		seq = G(it, "sequence"), win = G(it, "window"),
		keys[i].position =
			K(pos, "NSNumber") ? mak4_double(pos) : HUGE_VAL,
		keys[i].sequence = K(seq, "NSNumber") ? ULL(seq) :
		                   win                ? ULL(win) :
		                                        0,
		keys[i].index = i;
	mak4_status_order(keys, n);
	for (i = 0; i < n; i++)
		e = A(given, keys[i].index),
		MV2(items, "replaceObjectAtIndex:withObject:", size_t, i, id,
		    e),
		cells[i].length = mak4_double(G(e, "length")),
		exp = exp == SIZE_MAX &&
		                      ISTR(G(e, "applet"), "controlcenter") ?
		              i :
		              exp;
	*width = tray_grid(cells, n, exp, t);
	for (i = 0; i < n; i++)
		e = A(items, i), P(e, "x", MN(cells[i].x)),
		P(e, "y", MN(cells[i].y)), P(e, "width", MN(cells[i].width)),
		P(e, "height", MN(cells[i].height));
	return CFRelease(given), free(keys), free(cells), items;
}
