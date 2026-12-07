#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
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
		memcpy(&output, (unsigned char *)space + 0x58,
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
	rebuild(0, ^unsigned char(void *space) {
	  (void)space;
	  return 1;
	});
}

int
mak4_menu_output_prepare(void (*walk)(void (^)(void *)),
                         void (*set_needs)(void *, uint64_t), uint64_t flags)
{
	__block void **spaces = NULL;
	__block size_t count = 0, cap = 0;
	__block int failed = 0;
	size_t i;

	walk(^(void *space) {
	  void **grown;
	  size_t next;

	  if (!space || failed)
		  return;
	  if (count == cap) {
		  next = cap ? cap * 2 : 8;
		  grown = realloc(spaces, next * sizeof(*spaces));
		  if (!grown) {
			  failed = 1;
			  return;
		  }
		  spaces = grown;
		  cap = next;
	  }
	  spaces[count++] = space;
	});
	if (failed) {
		free(spaces);
		return -1;
	}
	/* SkyLight 26B131 bit 10 (0x400) defers MenuBarAgent metrics rebuilds
	 * during multi-Space walks so metrics rebuild once all Spaces exist.
	 */
	for (i = 0; i < count; i++)
		set_needs(spaces[i], i + 1 < count ? (flags | 0x400u) : flags);
	free(spaces);
	return 0;
}
