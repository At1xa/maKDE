#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../src/menubar/battery-icon.h"

#define CHECK(e) do { if (!(e)) { printf("%s:%d: failed %s\n", __FILE__, \
    __LINE__, #e); return 1; } } while (0)

static int
is(int present, int percent, int plugged, const char *want)
{
	char name[32];

	battery_icon(present, percent, plugged, name, sizeof(name));
	return !strcmp(name, want);
}

int
main(void)
{
	/* BatteryIcon.qml fillElement thresholds. */
	CHECK(is(1, 100, 0, "battery-100"));
	CHECK(is(1, 95, 0, "battery-100"));
	CHECK(is(1, 94, 0, "battery-090"));
	CHECK(is(1, 85, 0, "battery-090"));
	CHECK(is(1, 84, 0, "battery-080"));
	CHECK(is(1, 15, 0, "battery-020"));
	CHECK(is(1, 14, 0, "battery-010"));
	CHECK(is(1, 6, 0, "battery-010"));
	CHECK(is(1, 5, 0, "battery-000"));
	CHECK(is(1, 0, 0, "battery-000"));
	/* Plugged in is -charging, also when full. */
	CHECK(is(1, 100, 1, "battery-100-charging"));
	CHECK(is(1, 50, 1, "battery-050-charging"));
	CHECK(is(0, 50, 1, "battery-missing"));
	puts("PASS: battery icon names follow BatteryIcon.qml");
	return 0;
}
