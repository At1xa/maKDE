#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/menu-output.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static unsigned char spaces[3][0xc0];
static unsigned rebuilds;

static void
rebuild(int type, Mak4MenuOutputTest test)
{
	unsigned i;

	CHECK(type == 0);
	CHECK(test(NULL));
	for (i = 0; i < 3; i++) {
		CHECK(spaces[i][0xb2] == 1);
		CHECK(test(spaces[i]));
	}
	rebuilds++;
}

static void
walk(void (^visit)(void *))
{
	unsigned i;

	visit(NULL);
	for (i = 0; i < 3; i++)
		visit(spaces[i]);
}

int
main(void)
{
	unsigned char expected[sizeof(spaces)];
	void *output = spaces;
	unsigned i;

	CHECK(mak4_menu_output_count(walk) == 0);
	memcpy(spaces[0] + 0x60, &output, sizeof(output));
	memcpy(spaces[2] + 0x60, &output, sizeof(output));
	CHECK(mak4_menu_output_count(walk) == 2);
	memcpy(expected, spaces, sizeof(spaces));
	for (i = 0; i < 3; i++)
		expected[i * sizeof(spaces[0]) + 0xb2] = 1;
	mak4_menu_output_recreate(walk);
	CHECK(!memcmp(expected, spaces, sizeof(spaces)));
	mak4_menu_output_recreate(walk);
	CHECK(!memcmp(expected, spaces, sizeof(spaces)));
	CHECK(mak4_menu_output_count(walk) == 2);
	memset(spaces, 0, sizeof(spaces));
	CHECK(mak4_menu_output_count(walk) == 0);
	mak4_menu_output_rebuild(walk, rebuild);
	CHECK(rebuilds == 1);
	CHECK(!mak4_menu_output_count(walk));
	puts("PASS: menu output census and isolated recreate flags");
	return 0;
}
