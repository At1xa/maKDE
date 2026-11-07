#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/menu-visibility.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static unsigned char space[0x88], links[4][0x300];
static int fixed;

static int
stationary(void *value)
{
	CHECK(value == space);
	return fixed;
}

static int
answer(struct mak4_menu_visibility *state, double reveal, double limit)
{
	memcpy(space + 0x80, &reveal, sizeof(reveal));
	memcpy(links[3] + 0xe0, &limit, sizeof(limit));
	return mak4_menu_visibility_answer(state, space);
}

int
main(void)
{
	static const size_t offsets[] = {0x20, 0xe0, 0x290};
	void *session = links[0], *next;
	struct mak4_menu_visibility state = {&session, stationary, 0, 0};
	size_t i;
	unsigned shown;

	for (i = 0; i < 3; i++) {
		next = links[i + 1];
		memcpy(links[i] + offsets[i], &next, sizeof(next));
	}
	CHECK(answer(&state, 1, 0));
	CHECK(answer(&state, .01, 0));
	CHECK(!answer(&state, 0, 1));
	CHECK(!answer(&state, -1, 1));
	CHECK(!answer(&state, NAN, 1));
	fixed = 1;
	CHECK(answer(&state, 1, .01));
	CHECK(!answer(&state, 1, 0));
	CHECK(!answer(&state, 1, -1));
	CHECK(!answer(&state, 0, 1));
	CHECK(!answer(&state, NAN, 1));
	CHECK(answer(&state, 1, NAN));
	CHECK(state.answers == 11 && state.visible == 4);
	shown = state.visible;
	for (i = 0; i < 3; i++) {
		next = NULL;
		memcpy(links[i] + offsets[i], &next, sizeof(next));
		CHECK(!answer(&state, 1, 1));
		next = links[i + 1];
		memcpy(links[i] + offsets[i], &next, sizeof(next));
	}
	state.session = NULL;
	CHECK(!answer(&state, 1, 1));
	fixed = 0;
	CHECK(answer(&state, 1, 0));
	CHECK(state.answers == 16 && state.visible == shown + 1);
	puts("PASS: retired menu visibility, stationary limits "
	    "and session loss");
	return 0;
}
