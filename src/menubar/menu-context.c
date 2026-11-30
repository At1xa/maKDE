#include <ptrauth.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "menu-context.h"

unsigned
mak4_menu_context_count(void (*walk)(void (^)(void *)))
{
	__block unsigned count = 0;

	walk(^(void *space) {
	  void *context;

	  if (!space)
		  return;
	  memcpy(&context, (unsigned char *)space + 0xc8, sizeof(context));
	  count += context != NULL;
	});
	return count;
}

int
mak4_menu_context_clear(void *space, void (*destroy)(void *))
{
	unsigned char *bytes = space;
	void *context, *output58, *output60;

	if (!space || !destroy || bytes[0xb3])
		return 0;
	memcpy(&output58, bytes + 0x58, sizeof(output58));
	memcpy(&output60, bytes + 0x60, sizeof(output60));
	memcpy(&context, bytes + 0xc8, sizeof(context));
	if (output58 || output60 || !context)
		return 0;
	destroy(context);
	free(context);
	context = NULL;
	memcpy(bytes + 0xc8, &context, sizeof(context));
	return 1;
}

int
mak4_menu_context_clear_ops(void *space,
                            const struct mak4_menu_context_ops *ops)
{
	unsigned char *bytes = space;
	void *context, *output;
	void **vtable;
	void (*dtor)(void *);

	if (!space || !ops || !ops->queue || !ops->debounce ||
	    !ops->deschedule || bytes[0xb3])
		return 0;
	memcpy(&output, bytes + 0x58, sizeof(output));
	memcpy(&context, bytes + 0xc8, sizeof(context));
	if (output || !context)
		return 0;
	if (bytes[0xb7]) {
		bytes[0xb7] = 0;
		ops->deschedule(ops->queue, ops->debounce, space);
	}
	vtable = ptrauth_auth_data(
		*(void **)context, ptrauth_key_process_independent_data,
		ptrauth_blend_discriminator(context, 0x540a));
	dtor = (void (*)(void *))ptrauth_auth_function(
		vtable[1], ptrauth_key_function_pointer,
		ptrauth_blend_discriminator(&vtable[1], 0xab42));
	dtor(context);
	context = NULL;
	memcpy(bytes + 0xc8, &context, sizeof(context));
	return 1;
}
