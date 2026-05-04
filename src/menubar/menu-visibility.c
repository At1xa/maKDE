#include <stddef.h>
#include <string.h>

#include "menu-visibility.h"

int
mak4_menu_visibility_answer(struct mak4_menu_visibility *state, void *space)
{
	static const size_t offsets[] = {0x20, 0xe0, 0x290};
	unsigned char *bytes = space, *chain;
	double reveal, limit;
	size_t i;
	int shown;

	++state->answers;
	memcpy(&reveal, bytes + 0x80, sizeof(reveal));
	if (state->stationary(space)) {
		/* SkyLight 995bcbdd56563d16bfa10ab357c2a13e,
		 * _XIsMenuBarVisibleOnSpace at 0x185fdc7d0. */
		chain = state->session ? *state->session : NULL;
		for (i = 0; chain && i < sizeof(offsets) / sizeof(*offsets);
		    i++)
			memcpy(&chain, chain + offsets[i], sizeof(chain));
		if (!chain)
			return 0;
		memcpy(&limit, chain + 0xe0, sizeof(limit));
		if (!(reveal < limit))
			reveal = limit;
	}
	shown = reveal > 0;
	state->visible += shown;
	return shown;
}
