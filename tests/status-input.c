#include <CoreGraphics/CGGeometry.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/status-input.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	struct mak4_status_input in, before;
	const char *invalid[] = {
		"", "0 1 0 0 1 0", "-1 1 0 0 1 0", "1x 1 0 0 1 0",
		"9223372036854775808 1 0 0 1 0", "1 0 0 0 1 0",
		"1 23 0 0 1 0", "1 1x 0 0 1 0", "1 1 nan 0 1 0",
		"1 1 0 inf 1 0", "1 1 0 0 -1 0", "1 1 0 0 1 1e999",
		"1 1 0 0 1 0 ", "1  1 0 0 1 0", " 1 1 0 0 1 0",
		"1 1 0 0 1 0 extra", "1 10 0 0 1 0 0 1 0 0 65536 20",
		"1 10 0 0 1 0 0 1 0 -1 49 20",
		"1 10 0 0 1 0 0 1 0 0 49 2g",
		"1 10 0 0 1 0 0 1 0 0 49 2",
		"1 10 0 0 1 0 0 1 0 0 49 20 trailing",
		"1 10 0 0 1 0 0 1 0 18446744073709551616 49 20"
	};
	char text[256];
	unsigned types[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12,
	    22, 25, 26, 27};
	size_t i;

	CHECK(mak4_status_input_parse("4294967297 1 -2.5 24 1.25 0", &in));
	CHECK(in.identity == UINT64_C(4294967297) && in.type == 1);
	CHECK(in.point.x == -2.5 && in.point.y == 24 && in.time == 1.25);
	CHECK(in.clicks == 1 && !in.hasflags && !in.charshex);
	CHECK(mak4_status_input_parse(
	    "1 22 2 3 4 3.5 -2.25 2 3 1572864 49 e282ac", &in));
	CHECK(in.deltaX == -2.25 && in.deltaY == 3.5 && in.clicks == 2);
	CHECK(in.button == 3 && in.flags == 1572864 && in.hasflags);
	CHECK(in.keycode == 49 && !strcmp(in.charshex, "e282ac"));
	CHECK(mak4_status_input_parse(
	    "9223372036854775807 10 0 0 0 0 0 0 0 "
	    "18446744073709551615 65535 -", &in));
	CHECK(in.identity == INT64_MAX && in.flags == UINT64_MAX);
	CHECK(in.keycode == 65535 && in.clicks == 0);
	strcpy(text, "1 10 0 0 1 0 0 1 0 0 49 ");
	i = strlen(text);
	memset(text + i, 'a', 128);
	text[i + 128] = '\0';
	CHECK(mak4_status_input_parse(text, &in));
	text[i + 128] = 'a';
	text[i + 129] = 'a';
	text[i + 130] = '\0';
	CHECK(!mak4_status_input_parse(text, &in));
	for (i = 0; i < sizeof(types) / sizeof(*types); i++) {
		snprintf(text, sizeof(text), "1 %u 0 0 1 0", types[i]);
		CHECK(mak4_status_input_parse(text, &in));
	}
	memset(&in, 0x5a, sizeof(in));
	before = in;
	for (i = 0; i < sizeof(invalid) / sizeof(*invalid); i++) {
		CHECK(!mak4_status_input_parse(invalid[i], &in));
		CHECK(!memcmp(&in, &before, sizeof(in)));
	}
	CHECK(!mak4_status_input_parse(NULL, &in));
	CHECK(!mak4_status_input_parse("1 1 0 0 1 0", NULL));
	puts("PASS: legacy and extended status input; malformed packets "
	    "leave output unchanged");
	return 0;
}
