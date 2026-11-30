/* Status-item state of menu Spaces whose native output is retired.
 * Matched dynamically against loaded SkyLight (macOS 27.2.1 / 26B131). */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "arm64-match.h"
#include "menu-status.h"
#include "menu-status-code.h"
#include "server-menu-status.h"
#include "server-skylight.h"

/* PKGSystemStatusBarUpdateSpaceAssignmentAndPositioning (26B131):
 *   pacibsp
 *   sub sp, sp, #0x70
 *   stp x24, x23, [sp, #0x30]
 *   stp x22, x21, [sp, #0x40]
 */
static const uint32_t assign_prologue[4] = { 0xd503237fu, 0xd101c3ffu,
                                             0xa9035ff8u, 0xa90457f6u };

static struct mak4_menu_status state;

static uint32_t *
assign_site(const char **error)
{
	/* update_menu_status_on_space (26B131):
	 *   ldrb w8, [x22, #0xb]; and w8, w8, #1; strb w8, [x20, #0xb2]
	 *   ldrb w8, [x22, #0xa]; and w8, w8, #1; strb w8, [x20, #0xb1]
	 *   ldrb w8, [x22, #0xe]; and w8, w8, #1; strb w8, [x20, #0xb0]
	 *   cmp  x21, #0x8
	 *   b.eq +0xc
	 *   mov  x0, x20
	 *   bl   PKGSystemStatusBarUpdateSpaceAssignmentAndPositioning
	 */
	static const uint32_t words[13] = {
		0x39402ec8u, 0x12000108u, 0x3902ca88u, 0x39402ac8u,
		0x12000108u, 0x3902c688u, 0x39403ac8u, 0x12000108u,
		0x3902c288u, 0xf10022bfu, 0x54000060u, 0xaa1403e0u,
		0x94000000u
	};
	static const uint32_t masks[13] = {
		0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
		0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
		0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
		0xfc000000u
	};
	const uint32_t *text, *match, *target;
	size_t count;

	if (!mak4_skylight_text(&text, &count)) {
		if (error)
			*error = "SkyLight image is not admitted; "
				 "menu-bar status left to WindowServer";
		return NULL;
	}
	match = mak4_arm64_find_unique(text, count, words, masks, 13);
	target = match ? mak4_arm64_branch_target(match + 12) : NULL;
	if (!target || target < text || target + 4 > text + count ||
	    (!mak4_menu_status_hooked(target) &&
	     memcmp(target, assign_prologue, sizeof(assign_prologue)))) {
		if (error)
			*error = "SkyLight menu-bar status routine does not "
				 "match its recovered instructions";
		return NULL;
	}
	return (uint32_t *)target;
}

struct mak4_menu_status *
mak4_server_menu_status_state(void)
{
	return &state;
}

int
mak4_server_menu_status_installed(void)
{
	uint32_t *target = assign_site(NULL);

	return target && mak4_menu_status_hooked(target);
}

const char *
mak4_server_menu_status_install(void (*patch)(uint32_t *, const uint32_t *,
                                              size_t),
                                const float background[3])
{
	const char *error = NULL;
	uint32_t *target;

	if (!(target = assign_site(&error)))
		return error;
	if (background) {
		float luma = 0.2126f * background[0] +
		             0.7152f * background[1] + 0.0722f * background[2];
		state.appearance = luma < 0.5f ? 1 : 0;
	}
	if (mak4_menu_status_hook_owns(target))
		return NULL;
	/* On 26B131, ___PKGRebuildMenuBarsIfNeeded_block_invoke invokes
	 * update_menu_status_on_space and status assignment when Space+0x58
	 * is NULL; keep state.update NULL so the continuation runs native
	 * status assignment while context_ops clears MenuBarContext. */
	state.front = NULL;
	state.info = NULL;
	state.update = NULL;
	state.assign = NULL;
	state.session = NULL;
	state.destroy_context = NULL;
	state.updates = 0;
	state.contexts = 0;
	state.context_ops = NULL;
	return mak4_menu_status_hook(target, assign_prologue, &state, patch);
}

const char *
mak4_server_menu_status_remove(void (*patch)(uint32_t *, const uint32_t *,
                                             size_t))
{
	uint32_t *target = assign_site(NULL);

	state.context_ops = NULL;
	if (target && mak4_menu_status_hooked(target))
		patch(target, assign_prologue, 4);
	return NULL;
}
