#include <stdio.h>
#include "call.h"
int
main(int ac, char **av)
{
	CFMessagePortRef p;
	int st;
	if (ac < 3) {
		fputs("usage: dock-call PORT ARG...\n", stderr);
		return 2;
	}
	if (!(p = mak4_dock_port(av[1])))
		return 3;
	st = mak4_dock_send(p, ac - 2, av + 2, stdout);
	CFRelease(p);
	return st;
}
