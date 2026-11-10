/* Fullscreen title-bar companions placed by WindowServer while outputs are
 * retired. Matched dynamically against SkyLight (macOS 27.2.1 / 26B131). */
#include <CoreGraphics/CoreGraphics.h>
#include <notify.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "arm64-match.h"
#include "code-page.h"
#include "companion-trace.h"
#include "companions.h"
#include "reveal-notice.h"
#include "server-companions.h"
#include "server-skylight.h"

struct Resume {
	const CGRect *rect;
	uintptr_t epilogue;
};

struct CompanionSite {
	const uint32_t *entry;
	uint32_t *null_block;
	const uint32_t *epilogue;
};

static struct mak4_companions state;
static struct mak4_reveal_notices reveals;
static struct Resume resume;
static uint32_t saved_words[4];
static int saved_valid;
static void (*place_cb)(void *space, unsigned conn, double reveal);
static unsigned entries, null_spaces;

static int
post_reveal(void)
{
	return notify_post("org.mak4.panel.reveal");
}

static double
space_reveal(void *space)
{
	double amount = 0;

	if (space)
		memcpy(&amount, (const unsigned char *)space + 0x80,
		    sizeof(amount));
	return amount;
}

static void
walk_companions(void *space, unsigned conn, double reveal)
{
	mak4_companions_place(&state, space, conn, reveal);
}

__attribute__((used, visibility("hidden"))) struct Resume
mak4_companion_place(void *space, void *out_travel, double reveal)
{
	++entries;
	if (!space)
		++null_spaces;
	if (space && place_cb)
		mak4_reveal_step(&reveals, space, 0, state.native.reveal,
		    place_cb, post_reveal);
	(void)out_travel;
	(void)reveal;
	return resume;
}

/* Entered by branch from the patched null-output block inside
 * reposition_one_menu_bar: x0 space, x1 out_travel, d0 reveal. */
__asm__(
    ".text\n"
    ".p2align 2\n"
    ".private_extern _mak4_companion_stub\n"
    "_mak4_companion_stub:\n"
    "bl _mak4_companion_place\n"
    "ldp d8,d11,[x0]\n"
    "ldp d9,d10,[x0,#16]\n"
    "br x1\n"
);
extern void mak4_companion_stub(void);

static int
resolve_site(struct CompanionSite *out, const char **error)
{
	/* reposition_one_menu_bar (26B131):
	 *   ldr     x19, [x0, #0x58]
	 *   cbz     x19, null_block
	 *   mov     x21, x1
	 *   mov.16b v12, v0
	 *   mov     x20, x0
	 *   bl      calculate_menu_bar_max_companion_height
	 *   mov.16b v11, v0
	 *   mov     x0, x20
	 *   bl      menu_bar_bounds_for_space
	 */
	static const uint32_t words[] = {
		0xf9402c13u, 0xb4000013u, 0xaa0103f5u, 0x4ea01c0cu,
		0xaa0003f4u, 0x94000000u, 0x4ea01c0bu, 0xaa1403e0u,
		0x94000000u
	};
	static const uint32_t masks[] = {
		0xffffffffu, 0xff00001fu, 0xffffffffu, 0xffffffffu,
		0xffffffffu, 0xfc000000u, 0xffffffffu, 0xffffffffu,
		0xfc000000u
	};
	const uint32_t *text, *match, *null_block, *epilogue;
	size_t count;
	int64_t disp;

	if (!mak4_skylight_text(&text, &count)) {
		if (error)
			*error = "SkyLight image is not admitted; "
			    "companions left to WindowServer";
		return 0;
	}
	match = mak4_arm64_find_unique(text, count, words, masks, 9);
	if (!match) {
		if (error)
			*error = "SkyLight companion reposition does not "
			    "match its recovered instructions";
		return 0;
	}
	disp = mak4_arm64_sext((match[1] >> 5) & 0x7ffffu, 19);
	null_block = match + 1 + disp;
	if (null_block < text || null_block + 16 > text + count) {
		if (error)
			*error = "SkyLight companion null block is out of "
			    "bounds";
		return 0;
	}
	epilogue = mak4_arm64_branch_target(null_block + 4);
	if (!epilogue || epilogue <= null_block + 16 ||
	    epilogue >= text + count) {
		if (error)
			*error = "SkyLight companion epilogue branch is "
			    "invalid";
		return 0;
	}
	out->entry = match;
	out->null_block = (uint32_t *)null_block;
	out->epilogue = epilogue;
	return 1;
}

static int
resolve_helpers(const struct CompanionSite *site, const char **error)
{
	/* Walk block literal setup -> PKGManagedMenuSpaceWalkMenuBarCompanionWindows:
	 *   add x1, sp, #0x50
	 *   mov x0, x20
	 *   bl  walk
	 */
	static const uint32_t walk_words[] = {
		0x910143e1u, 0xaa1403e0u, 0x94000000u
	};
	static const uint32_t walk_masks[] = {
		0xffffffffu, 0xffffffffu, 0xfc000000u
	};
	struct mak4_companion_native *n = &state.native;
	const uint32_t *height_fn, *bounds_fn, *offset_fn, *stationary_fn;
	const uint32_t *walk_match, *walk_fn, *invoke_fn, *window_bounds_fn;
	uintptr_t session_slot, invoke_addr;
	size_t i;

	height_fn = mak4_arm64_branch_target(site->entry + 5);
	bounds_fn = mak4_arm64_branch_target(site->entry + 8);
	offset_fn = mak4_arm64_branch_target(site->entry + 14);
	stationary_fn = mak4_arm64_branch_target(site->entry + 17);
	session_slot = mak4_arm64_adrp_ldr64(site->null_block + 6);
	if (!height_fn || !bounds_fn || !offset_fn || !stationary_fn ||
	    !session_slot) {
		if (error)
			*error = "SkyLight companion helpers do not match "
			    "their recovered calls";
		return 0;
	}
	for (i = 0; i < 3; i++) {
		uint32_t w = site->null_block[9 + i * 2];

		if ((w & 0xffc003ffu) != 0xf9400108u) {
			if (error)
				*error = "SkyLight companion session chain "
				    "does not match its recovered loads";
			return 0;
		}
		state.session_offsets[i] =
		    (size_t)((w >> 10) & 0xfffu) * 8u;
	}
	walk_match = mak4_arm64_find_unique(site->null_block + 6,
	    (size_t)(site->epilogue - (site->null_block + 6)),
	    walk_words, walk_masks, 3);
	if (!walk_match || walk_match < site->null_block + 18) {
		if (error)
			*error = "SkyLight companion walk call does not match "
			    "its recovered instructions";
		return 0;
	}
	walk_fn = mak4_arm64_branch_target(walk_match + 2);
	invoke_addr = mak4_arm64_adrp_add(walk_match - 12);
	invoke_fn = (const uint32_t *)invoke_addr;
	window_bounds_fn = invoke_fn ?
	    mak4_arm64_branch_target(invoke_fn + 17) : NULL;
	if (!walk_fn || !invoke_fn || !window_bounds_fn) {
		if (error)
			*error = "SkyLight companion closure helpers do not "
			    "match their recovered instructions";
		return 0;
	}
	state.session = (void **)session_slot;
	n->height = mak4_skylight_sign_fn(height_fn);
	n->bounds = mak4_skylight_sign_fn(bounds_fn);
	n->offset = mak4_skylight_sign_fn(offset_fn);
	n->stationary = mak4_skylight_sign_fn(stationary_fn);
	n->walk = mak4_skylight_sign_fn(walk_fn);
	n->invoke = mak4_skylight_sign_fn(invoke_fn);
	n->windowBounds = mak4_skylight_sign_fn(window_bounds_fn);
	n->appBarInfo = NULL;
	n->reveal = space_reveal;
	return 1;
}

struct mak4_companions *
mak4_server_companions_state(void)
{
	return &state;
}

struct mak4_reveal_notices *
mak4_server_companions_reveals(void)
{
	return &reveals;
}

unsigned
mak4_server_companions_entries(void)
{
	return entries;
}

unsigned
mak4_server_companions_null_spaces(void)
{
	return null_spaces;
}

void
mak4_server_companions_set_place(void (*place)(void *, unsigned, double))
{
	place_cb = place;
}

int
mak4_server_companions_installed(void)
{
	struct CompanionSite site;

	return resolve_site(&site, NULL) &&
	    !memcmp(site.null_block, mak4_code_jump, sizeof(mak4_code_jump));
}

const char *
mak4_server_companions_install(
    void (*patch)(uint32_t *, const uint32_t *, size_t), double height)
{
	struct CompanionSite site;
	const char *error = NULL;
	uint32_t words[4];
	uintptr_t got_slot, stub;
	int already_installed;

	if (!resolve_site(&site, &error) || !resolve_helpers(&site, &error))
		return error;
	already_installed = !memcmp(site.null_block, mak4_code_jump,
	    sizeof(mak4_code_jump));
	if (!already_installed) {
		got_slot = mak4_arm64_adrp_ldr64(site.null_block);
		if (!got_slot || site.null_block[2] != 0x6d402d08u ||
		    site.null_block[3] != 0x6d412909u)
			return "SkyLight companion null block does not match "
			    "its recovered instructions";
		memcpy(saved_words, site.null_block, sizeof(saved_words));
		saved_valid = 1;
		resume.rect = *(const CGRect **)got_slot;
		resume.epilogue = (uintptr_t)site.epilogue;
		entries = 0;
		null_spaces = 0;
		state.placements = 0;
		state.moves = 0;
		mak4_companion_trace_clear(&state.trace);
		mak4_reveal_notices_clear(&reveals);
		reveals.posts = 0;
		reveals.failures = 0;
	} else if (!saved_valid) {
		return "SkyLight companion placement was patched without "
		    "saved restore words";
	}
	state.bar_height = height;
	if (!place_cb)
		place_cb = walk_companions;
	stub = (uintptr_t)ptrauth_strip((void *)mak4_companion_stub,
	    ptrauth_key_function_pointer);
	words[0] = mak4_code_jump[0];
	words[1] = mak4_code_jump[1];
	words[2] = (uint32_t)stub;
	words[3] = (uint32_t)(stub >> 32);
	patch(site.null_block, words, 4);
	return NULL;
}

const char *
mak4_server_companions_remove(
    void (*patch)(uint32_t *, const uint32_t *, size_t))
{
	struct CompanionSite site;
	const char *error = NULL;

	if (resolve_site(&site, &error) &&
	    !memcmp(site.null_block, mak4_code_jump, sizeof(mak4_code_jump))) {
		if (!saved_valid)
			return "SkyLight companion placement has no saved "
			    "restore words";
		patch(site.null_block, saved_words, 4);
	}
	state.bar_height = 0;
	mak4_reveal_notices_clear(&reveals);
	mak4_companion_trace_clear(&state.trace);
	return NULL;
}
