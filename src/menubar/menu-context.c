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
		memcpy(&context, (unsigned char *)space + 0xc8,
		    sizeof(context));
		count += context != NULL;
	});
	return count;
}

int
mak4_menu_context_clear(void *space, void (*destroy)(void *))
{
	unsigned char *bytes = space;
	void *context, *output;

	if (!space || !destroy || bytes[0xb3])
		return 0;
	memcpy(&output, bytes + 0x60, sizeof(output));
	memcpy(&context, bytes + 0xc8, sizeof(context));
	if (output || !context)
		return 0;
	/* Match 185cf71c0..185cf71d8 and 185e03f68..185e03f78 without
	 * the full clear's reveal, animation and other-window resets. */
	destroy(context);
	free(context);
	context = NULL;
	memcpy(bytes + 0xc8, &context, sizeof(context));
	return 1;
}
