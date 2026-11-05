#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/reveal-state.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	CHECK(mak4_reveal_travel(.5, 49, 0, 0, 0) == 25);
	CHECK(mak4_reveal_travel(.5, 48, 0, 0, 0) == 24);
	CHECK(mak4_reveal_travel(.25, 49, 0, 0, 0) == 37);
	CHECK(mak4_reveal_travel(.99, 48, 0, 0, 0) == 0);
	CHECK(mak4_reveal_travel(0, 48, 0, 0, 0) == 48);
	CHECK(mak4_reveal_travel(1, 48, 0, 0, 0) == 0);
	CHECK(mak4_reveal_travel(.5, 48, 20, 10, 0) == 29);
	CHECK(mak4_reveal_travel(.5, 48, 10, 20, 0) == 29);
	CHECK(mak4_reveal_travel(.5, 48, 20, 10, 1) == 0);
	CHECK(mak4_reveal_travel(-1, 48, 0, 0, 0) == 0);
	CHECK(mak4_reveal_travel(2, 48, 0, 0, 0) == 0);
	CHECK(mak4_reveal_travel(NAN, 48, 0, 0, 0) == 0);
	CHECK(mak4_reveal_travel(.5, 48, NAN, 10, 0) == 29);
	CHECK(mak4_reveal_travel(.5, 48, 10, NAN, 0) == 29);
	puts("PASS: native reveal travel, range and nonfinite inputs");
	return 0;
}
