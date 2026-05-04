#include <stddef.h>
#include <string.h>

#include "menu-output.h"

unsigned
mak4_menu_output_count(void (*walk)(void (^)(void *)))
{
	__block unsigned count = 0;

	walk(^(void *space) {
		void *output;

		if (!space)
			return;
		memcpy(&output, (unsigned char *)space + 0x60,
		    sizeof(output));
		count += output != NULL;
	});
	return count;
}

void
mak4_menu_output_recreate(void (*walk)(void (^)(void *)))
{
	/* SkyLight 995bcbdd56563d16bfa10ab357c2a13e:
	 * rebuild_one_menu_bar consumes the recreate flag at Space+0xb2. */
	walk(^(void *space) {
		if (space)
			((unsigned char *)space)[0xb2] = 1;
	});
}

void
mak4_menu_output_rebuild(void (*walk)(void (^)(void *)),
    void (*rebuild)(int, Mak4MenuOutputTest))
{
	mak4_menu_output_recreate(walk);
	rebuild(0, ^_Bool(void *space) {
		(void)space;
		return 1;
	});
}
