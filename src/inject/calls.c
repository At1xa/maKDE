#include <dispatch/dispatch.h>

#include "calls.h"

/* Hidden: each image that links this keeps its own group. */
__attribute__((visibility("hidden"))) dispatch_group_t
mak4_calls(void)
{
	static dispatch_once_t once;
	static dispatch_group_t group;

	dispatch_once(&once, ^{
		group = dispatch_group_create();
	});
	return group;
}
