#include <sys/types.h>

#include "../src/runtime-ctl.h"

char *argv0 = "runtime";

int
main(int argc, char **argv)
{
	return mkd_rt_cli(argc, argv);
}
