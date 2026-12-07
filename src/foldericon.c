#include <stddef.h>

#include "icon-cache.h"

char *argv0 = "foldericon-core";

int
main(int argc, char **argv)
{
	return mkd_icon_main(argc, argv, 0);
}
