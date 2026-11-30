#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "menu-status.h"
#include "menu-context.h"

static int
shown(struct mak4_menu_status *state)
{
	static const size_t offsets[] = { 0x20, 0xd8, 8, 0 };
	unsigned char *chain = state->session ? *state->session : NULL;
	size_t i;

	for (i = 0; chain && i < sizeof(offsets) / sizeof(*offsets); i++)
		memcpy(&chain, chain + offsets[i], sizeof(chain));
	return chain && chain[0x34];
}

void
mak4_menu_status_rebuild(struct mak4_menu_status *state, void *space)
{
	unsigned char *bytes = space;
	void *output58, *output60;
	uint32_t connection;

	/* SkyLight 26B131 keeps output at Space+0x58 (legacy at +0x60).
	 * Space+0xb3 guards the native rebuild; +0xa4 holds appearance. */
	if (!state || !space || bytes[0xb3])
		return;
	memcpy(&output58, bytes + 0x58, sizeof(output58));
	if (state->context_ops && !output58)
		state->contexts +=
			mak4_menu_context_clear_ops(space, state->context_ops);
	if (!state->update)
		return;
	memcpy(&output60, bytes + 0x60, sizeof(output60));
	if (output58 || output60)
		return;
	connection = state->front(space);
	state->update(connection, space, state->info(connection, space),
	              shown(state) ? 1 : 0);
	memcpy(bytes + 0xa4, &state->appearance, sizeof(state->appearance));
	state->assign(space);
	++state->updates;
	state->contexts +=
		mak4_menu_context_clear(space, state->destroy_context);
}
