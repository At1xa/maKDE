#include <stdio.h>

#include "call.h"

int
main(int argc, char **argv)
{
	CFMessagePortRef port;
	int status;

	if (argc < 3) {
		fputs("usage: dock-call PORT ARG...\n", stderr);
		return 2;
	}
	if (!(port = mak4_dock_port(argv[1])))
		return 3;
	status = mak4_dock_send(port, argc - 2, argv + 2, stdout);
	CFRelease(port);
	return status;
}
