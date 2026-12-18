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
	if (!(p = mkd_dock_port(av[1])))
		return 3;
	st = mkd_dock_send(p, ac - 2, av + 2, stdout);
	CFMessagePortInvalidate(p);
	CFRelease(p);
	return st;
}
