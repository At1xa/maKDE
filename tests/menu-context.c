#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/menu-context.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static unsigned char spaces[3][0x140];
static void *model;
static unsigned destroyed;

static void
walk(void (^visit)(void *))
{
	unsigned i;

	visit(NULL);
	for (i = 0; i < 3; i++)
		visit(spaces[i]);
}

static void
destroy(void *context)
{
	CHECK(context == model);
	destroyed++;
}

int
main(void)
{
	unsigned char expected[sizeof(spaces)];
	void *output = spaces;
	unsigned i;

	CHECK(mak4_menu_context_count(walk) == 0);
	model = malloc(120);
	CHECK(model);
	memcpy(spaces[0] + 0xc8, &model, sizeof(model));
	CHECK(mak4_menu_context_count(walk) == 1);
	memcpy(spaces[0] + 0x60, &output, sizeof(output));
	memcpy(expected, spaces, sizeof(spaces));
	CHECK(!mak4_menu_context_clear(spaces[0], destroy));
	CHECK(!memcmp(expected, spaces, sizeof(spaces)) && !destroyed);
	memset(spaces[0] + 0x60, 0, sizeof(output));
	spaces[0][0xb3] = 1;
	memcpy(expected, spaces, sizeof(spaces));
	CHECK(!mak4_menu_context_clear(spaces[0], destroy));
	CHECK(!memcmp(expected, spaces, sizeof(spaces)) && !destroyed);
	spaces[0][0xb3] = 0;
	CHECK(!mak4_menu_context_clear(spaces[0], NULL));
	CHECK(!mak4_menu_context_clear(NULL, destroy));
	for (i = 0; i < 3; i++) {
		if (i) {
			model = malloc(120);
			CHECK(model);
			memcpy(spaces[0] + 0xc8, &model, sizeof(model));
		}
		memcpy(expected, spaces, sizeof(spaces));
		memset(expected + 0xc8, 0, sizeof(model));
		CHECK(mak4_menu_context_clear(spaces[0], destroy));
		CHECK(!memcmp(expected, spaces, sizeof(spaces)));
		CHECK(destroyed == i + 1);
		CHECK(!mak4_menu_context_count(walk));
		CHECK(!mak4_menu_context_clear(spaces[0], destroy));
	}
	puts("PASS: context release skips outputs and busy Spaces; "
	    "replacement and repeated release change only "
	    "the context pointer");
	return 0;
}
