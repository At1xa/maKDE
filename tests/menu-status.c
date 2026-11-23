#include "helpers.h"
#include <stdint.h>

#include "../src/menubar/menu-status.h"

static unsigned char space[0x140], links[5][0x100];
static void *context;
static unsigned calls;
static double visibility;
static uint32_t appearance;

static uint32_t front(void *v) { CHECK(v == space && calls++ == 0); return 7; }
static void *info(uint32_t c, void *v) { CHECK(c == 7 && v == space && calls++ == 1); return links; }
static void
update(uint32_t c, void *v, void *bar, double shown)
{
	uint32_t native_appearance = 99;
	CHECK(c == 7 && v == space && bar == links && calls++ == 2 && shown == visibility);
	memcpy(space + 0xa4, &native_appearance, sizeof(native_appearance));
}
static void
assign(void *v)
{
	uint32_t current;
	CHECK(v == space && calls++ == 3);
	memcpy(&current, space + 0xa4, sizeof(current));
	CHECK(current == appearance);
}
static void destroy(void *v) { CHECK(v == context && calls++ == 4); }

int
main(void)
{
	static const size_t offsets[] = {0x20, 0xd8, 8, 0};
	void *session = links[0], *next;
	struct mak4_menu_status state = { front, info, update, assign, &session, 1, 0, NULL, 0 };
	unsigned char expected[sizeof(space)];
	size_t i;

	appearance = 1;
	for (i = 0; i < 4; i++) {
		next = links[i + 1];
		memcpy(links[i] + offsets[i], &next, sizeof(next));
	}
	mak4_menu_status_rebuild(&state, NULL);
	space[0xb3] = 1; mak4_menu_status_rebuild(&state, space); space[0xb3] = 0;
	memcpy(space + 0x60, &session, sizeof(session));
	mak4_menu_status_rebuild(&state, space);
	CHECK(!calls && !state.updates);
	memset(space + 0x60, 0, sizeof(session));
	visibility = 1; links[4][0x34] = 1;
	mak4_menu_status_rebuild(&state, space);
	CHECK(calls == 4 && state.updates == 1);
	calls = 0; visibility = 0; appearance = state.appearance = 0; links[4][0x34] = 0;
	mak4_menu_status_rebuild(&state, space);
	CHECK(calls == 4 && state.updates == 2);
	for (i = 0; i < 4; i++) {
		calls = 0; next = NULL;
		memcpy(links[i] + offsets[i], &next, sizeof(next));
		mak4_menu_status_rebuild(&state, space);
		CHECK(calls == 4 && state.updates == i + 3);
		next = links[i + 1];
		memcpy(links[i] + offsets[i], &next, sizeof(next));
	}
	calls = 0; state.update = NULL;
	mak4_menu_status_rebuild(&state, space);
	CHECK(!calls && state.updates == 6);
	context = malloc(120); CHECK(context);
	memcpy(space + 0xc8, &context, sizeof(context));
	memcpy(expected, space, sizeof(space));
	memset(expected + 0xc8, 0, sizeof(context));
	state.update = update; state.destroy_context = destroy;
	mak4_menu_status_rebuild(&state, space);
	CHECK(calls == 5 && state.contexts == 1 && state.updates == 7 && !memcmp(space, expected, sizeof(space)));
	calls = 0;
	mak4_menu_status_rebuild(&state, space);
	CHECK(calls == 4 && state.contexts == 1 && state.updates == 8);
	puts("PASS: outputless status assignment, appearance and visibility state precede selective context release");
	return 0;
}
