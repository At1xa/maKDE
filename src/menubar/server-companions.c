/* Fullscreen title-bar companions placed by WindowServer while outputs are
 * retired. SkyLight UUID 995bcbdd-5656-3d16-bfa1-0ab357c2a13e. */
#include <CoreGraphics/CoreGraphics.h>
#include <notify.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>

#include "companion-code.h"
#include "companion-policy.h"
#include "companion-trace.h"
#include "companions.h"
#include "reveal-notice.h"
#include "server-companions.h"
#include "server-skylight.h"

struct Resume {
	const CGRect *rect;
	uintptr_t epilogue;
};

static const uint64_t epilogue_addr = 0x185cf9b10;
static const uint64_t session_control_ref = 0x1e7090338;
static const uint64_t null_rect_addr = 0x1ed552a70;

static const struct mak4_skylight_routine reposition = {
	0x185cf94cc, {0xd503237f, 0xd10603ff, 0x6d0e3bef, 0x6d0f33ed}
};
static const struct mak4_skylight_routine companion_height = {
	0x185cfc0c4, {0xd503237f, 0xd101c3ff, 0x6d0523e9, 0xa9067bfd}
};
static const struct mak4_skylight_routine bar_bounds = {
	0x185cf8e94, {0xd503237f, 0x6dbb2beb, 0x6d0123e9, 0xa90257f6}
};
static const struct mak4_skylight_routine maximum_offset = {
	0x185e08af4, {0xd503237f, 0xd101c3ff, 0x6d0523e9, 0xa9067bfd}
};
static const struct mak4_skylight_routine stationary = {
	0x185e08854, {0xd503237f, 0xa9be4ff4, 0xa9017bfd, 0x910043fd}
};
static const struct mak4_skylight_routine walk_companions_fn = {
	0x185e081d0, {0xd503237f, 0xd10103ff, 0xa9037bfd, 0x9100c3fd}
};
static const struct mak4_skylight_routine invoke_companion = {
	0x185cfc1a8, {0xd503237f, 0xd10303ff, 0x6d0633ed, 0x6d072beb}
};
static const struct mak4_skylight_routine window_bounds = {
	0x185cfaa94, {0xd503237f, 0xa9bf7bfd, 0x910003fd, 0x9033c2c8}
};
static const struct mak4_skylight_routine canonical_reveal = {
	0x185e078d8, {0xb0309448, 0xf9419d08, 0xb40000c8, 0xf9401108}
};
static const struct mak4_skylight_routine app_bar_info = {
	0x185cf5e5c, {0xd503237f, 0xd10543ff, 0xa9134ff4, 0xa9147bfd}
};

static struct mak4_companions state;
static struct mak4_reveal_notices reveals;
static struct Resume resume;
static void (*place_cb)(void *space, unsigned conn, double reveal);
static unsigned entries, null_spaces;

static int
post_reveal(void)
{
	return notify_post("org.mak4.panel.reveal");
}

static void
walk_companions(void *space, unsigned conn, double reveal)
{
	mak4_companions_place(&state, space, conn, reveal);
}

__attribute__((used, visibility("hidden"))) struct Resume
mak4_companion_place(void *space, unsigned conn, double reveal)
{
	++entries;
	if (!space)
		++null_spaces;
	if (space && place_cb)
		mak4_reveal_step(&reveals, space, conn, state.native.reveal,
		    place_cb, post_reveal);
	(void)reveal;
	return resume;
}

/* Entered by branch from the patched null block inside
 * reposition_one_menu_bar: x0 space, w1 connection, d0 reveal. */
__asm__(
    ".text\n"
    ".p2align 2\n"
    ".private_extern _mak4_companion_stub\n"
    "_mak4_companion_stub:\n"
    "bl _mak4_companion_place\n"
    "ldp d8,d14,[x0]\n"
    "ldp d9,d10,[x0,#16]\n"
    "br x1\n"
);
extern void mak4_companion_stub(void);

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
	intptr_t slide = mak4_skylight_slide();

	return slide ? mak4_companion_installed(slide) : 0;
}

static const char *
admit(void)
{
	const char *error = NULL;

	if (!mak4_skylight_slide())
		return "SkyLight is not the reverse-engineered build; "
		    "companions left to WindowServer";
	if (!mak4_skylight_resolve(&reposition, &error))
		return error;
	return NULL;
}

const char *
mak4_server_companions_install(
    void (*patch)(uint32_t *, const uint32_t *, size_t), double height)
{
	const char *error = NULL;
	intptr_t slide;
	struct mak4_companion_native *n = &state.native;
	uintptr_t stub;

	if ((error = admit()))
		return error;
	slide = mak4_skylight_slide();
	state.bar_height = height;
	state.session = (void **)(session_control_ref + slide);
	if (!(n->height = mak4_skylight_resolve(&companion_height, &error)) ||
	    !(n->bounds = mak4_skylight_resolve(&bar_bounds, &error)) ||
	    !(n->offset = mak4_skylight_resolve(&maximum_offset, &error)) ||
	    !(n->stationary = mak4_skylight_resolve(&stationary, &error)) ||
	    !(n->walk = mak4_skylight_resolve(&walk_companions_fn, &error)) ||
	    !(n->invoke = mak4_skylight_resolve(&invoke_companion, &error)) ||
	    !(n->windowBounds = mak4_skylight_resolve(&window_bounds,
	    &error)) ||
	    !(n->appBarInfo = mak4_skylight_resolve(&app_bar_info, &error)) ||
	    !(n->reveal = mak4_skylight_resolve(&canonical_reveal, &error)))
		return error;
	if (!mak4_companion_policy(slide, 1, patch))
		return "SkyLight companion visibility policy does not match "
		    "its recovered instructions";
	resume.rect = *(const CGRect **)(null_rect_addr + slide);
	resume.epilogue = (uintptr_t)(epilogue_addr + slide);
	if (!place_cb)
		place_cb = walk_companions;
	if (!mak4_companion_installed(slide)) {
		entries = 0;
		null_spaces = 0;
		state.placements = 0;
		state.moves = 0;
		mak4_companion_trace_clear(&state.trace);
		mak4_reveal_notices_clear(&reveals);
		reveals.posts = 0;
		reveals.failures = 0;
	}
	stub = (uintptr_t)ptrauth_strip((void *)mak4_companion_stub,
	    ptrauth_key_function_pointer);
	if (!mak4_companion_patch(slide, stub, patch))
		return "SkyLight companion placement does not match its "
		    "recovered instructions";
	return NULL;
}

const char *
mak4_server_companions_remove(
    void (*patch)(uint32_t *, const uint32_t *, size_t))
{
	intptr_t slide = mak4_skylight_slide();
	const char *error = NULL;

	if (!slide)
		return "SkyLight is not the reverse-engineered build; "
		    "companions left to WindowServer";
	if (!mak4_companion_policy(slide, 0, patch))
		return "SkyLight companion visibility policy does not match "
		    "its recovered instructions";
	if (mak4_companion_installed(slide)) {
		if ((error = admit()))
			return error;
		if (!mak4_companion_patch(slide, 0, patch))
			return "SkyLight companion placement does not match "
			    "its recovered instructions";
	}
	state.bar_height = 0;
	mak4_reveal_notices_clear(&reveals);
	mak4_companion_trace_clear(&state.trace);
	return NULL;
}
