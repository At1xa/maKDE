#include <dispatch/dispatch.h>
#include "calls.h"
__attribute__((visibility("hidden"))) dispatch_group_t
mak4_calls(void)
{
	static dispatch_once_t once;
	static dispatch_group_t grp;
	dispatch_once(&once, ^{
	  grp = dispatch_group_create();
	});
	return grp;
}
