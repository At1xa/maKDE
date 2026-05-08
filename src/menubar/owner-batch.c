#include <dispatch/dispatch.h>
#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "owner-batch.h"

int
mak4_owner_batch(int argc, const char *const *argv, int (^apply)(int))
{
	int *pids, *results, i, j, failed = 0;
	long value;

	if (argc <= 0 || !argv || !apply)
		return -1;
	pids = calloc((size_t)argc, sizeof(*pids));
	results = calloc((size_t)argc, sizeof(*results));
	if (!pids || !results)
		goto invalid;
	for (i = 0; i < argc; i++) {
		if (!argv[i] || !*argv[i] ||
		    strspn(argv[i], "0123456789") != strlen(argv[i]))
			goto invalid;
		errno = 0;
		value = strtol(argv[i], NULL, 10);
		if (errno || value <= 0 || value > INT_MAX)
			goto invalid;
		pids[i] = (int)value;
		for (j = 0; j < i; j++)
			if (pids[j] == pids[i])
				goto invalid;
	}
	dispatch_apply((size_t)argc,
	    dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
	    ^(size_t n) {
		results[n] = !apply(pids[n]);
	});
	for (i = 0; i < argc; i++)
		failed += results[i];
	free(results);
	free(pids);
	return failed;
invalid:
	free(results);
	free(pids);
	return -1;
}
