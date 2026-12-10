#include <sys/types.h>

#include "../src/runtime-ctl.h"

char *argv0 = "runtime";

int
main(int argc, char **argv)
{
	return mak4_rt_cli(argc, argv);
}
