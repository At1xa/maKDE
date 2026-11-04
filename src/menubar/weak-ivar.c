#include <objc/runtime.h>
#include <stddef.h>

#include "weak-ivar.h"

void *
mak4_weak_ivar_load(void *object, ptrdiff_t offset)
{
	if (!object)
		return NULL;
	return objc_loadWeak((id *)((char *)object + offset));
}

void
mak4_weak_ivar_store(void *object, ptrdiff_t offset, void *value)
{
	if (object)
		objc_storeWeak((id *)((char *)object + offset), value);
}
