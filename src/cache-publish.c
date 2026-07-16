#define _DARWIN_C_SOURCE

#include <sys/stdio.h>

#include <errno.h>
#include <stdio.h>

#include "cache-publish.h"

int
cache_publish(const char *temporary, const char *target)
{
	if (renamex_np(temporary, target, RENAME_EXCL) == 0)
		return 0;
	if (errno != EEXIST && errno != ENOTEMPTY)
		return -1;
	if (renamex_np(temporary, target, RENAME_SWAP) < 0)
		return -1;
	return 1;
}
