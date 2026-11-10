#include <CoreGraphics/CGGeometry.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "companion-trace.h"
#include "companions.h"
#include "reveal-state.h"

/* Captures read by SkyLight 995bcbdd56563d16bfa10ab357c2a13e,
 * reposition_one_menu_bar's block at 0x185cfc1a8. */
typedef char CaptureLayout[
    offsetof(struct mak4_companion_literal, mode) == 0x20 &&
    offsetof(struct mak4_companion_literal, bar) == 0x28 &&
    offsetof(struct mak4_companion_literal, travel) == 0x48 &&
    offsetof(struct mak4_companion_literal, space) == 0x50 ? 1 : -1];

static void
placement(struct mak4_companions *state, void *space, unsigned connection,
    double reveal, double height, double travel)
{
	unsigned char *bytes = space, *info;
	void *context;
	double current, target, info_current = -1, info_target = -1;
	int type;

	if (state->trace.count == MAK4_COMPANION_TRACE_LIMIT)
		return;
	memcpy(&type, bytes + 8, sizeof(type));
	memcpy(&current, bytes + 0x80, sizeof(current));
	memcpy(&target, bytes + 0x88, sizeof(target));
	memcpy(&context, bytes + 0xc8, sizeof(context));
	info = connection ? state->native.appBarInfo(connection, space) : NULL;
	if (info) {
		memcpy(&info_current, info + 0x20, sizeof(info_current));
		memcpy(&info_target, info + 0x28, sizeof(info_target));
	}
	mak4_companion_trace_add(&state->trace,
	    "space=%p type=%d ctx=%d conn=%u info=%d "
	    "icur=%.3f itgt=%.3f reveal=%.3f cur=%.3f tgt=%.3f "
	    "f134=%d f135=%d compH=%.1f travel=%.1f", space, type,
	    context != NULL, connection, info != NULL, info_current,
	    info_target, reveal, current, target, bytes[0x134], bytes[0x135],
	    height, travel);
}

void
mak4_companions_place(struct mak4_companions *state, void *space,
    unsigned connection, double reveal)
{
	static const size_t default_offsets[] = {0x20, 0xe0, 0x290};
	const size_t *offsets = state->session_offsets[0] ?
	    state->session_offsets : default_offsets;
	const struct mak4_companion_native *native = &state->native;
	struct mak4_companion_literal literal = {0}, *captured = &literal;
	unsigned char *chain;
	double height;
	float offset;
	int stationary;
	size_t i;

	height = native->height(space);
	literal.bar = native->bounds(space);
	offset = native->offset(space);
	stationary = native->stationary(space);
	if (state->bar_height > literal.bar.size.height)
		literal.bar.size.height = state->bar_height;
	literal.travel = mak4_reveal_travel(reveal, literal.bar.size.height,
	    height, offset, stationary);
	literal.space = space;
	chain = state->session ? *state->session : NULL;
	for (i = 0; chain && i < 3; ++i)
		memcpy(&chain, chain + offsets[i], sizeof(chain));
	if (chain)
		memcpy(&literal.mode, chain + 0x10, sizeof(literal.mode));
	++state->placements;
	placement(state, space, connection, reveal, height, literal.travel);
	native->walk(space, ^(void *menu_space, void *window) {
		CGRect before, after;

		++state->moves;
		if (state->trace.count == MAK4_COMPANION_TRACE_LIMIT) {
			native->invoke(captured, menu_space, window);
			return;
		}
		before = native->windowBounds(window);
		native->invoke(captured, menu_space, window);
		after = native->windowBounds(window);
		mak4_companion_trace_add(&state->trace,
		    "  win=%llu {%.0f,%.0f,%.0f,%.0f} -> "
		    "{%.0f,%.0f,%.0f,%.0f}",
		    (unsigned long long)((uintptr_t)window & 0xffffff),
		    before.origin.x, before.origin.y, before.size.width,
		    before.size.height, after.origin.x, after.origin.y,
		    after.size.width, after.size.height);
	});
}
