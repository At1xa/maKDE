#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/wifi-level.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: failed %s\n", \
                    __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

int
main(void)
{
	long rssi;
	int strength, expected;

	CHECK(mak4_wifi_level(LONG_MIN) == 0);
	CHECK(mak4_wifi_level(LONG_MAX) == -1);
	for (rssi = -1000; rssi <= 1000; rssi++) {
		strength = (int)(2 * (rssi + 100));
		if (strength < 0)
			strength = 0;
		if (strength > 100)
			strength = 100;
		expected = rssi >= 0 ? -1 : strength < 13 ? 0 :
		    strength < 38 ? 25 : strength < 63 ? 50 :
		    strength < 88 ? 75 : 100;
		CHECK(mak4_wifi_level(rssi) == expected);
	}
	puts("PASS: Wi-Fi signal quarters preserve calibrated thresholds "
	    "and handle the full long range");
	return 0;
}
