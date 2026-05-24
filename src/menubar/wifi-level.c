#include "wifi-level.h"

int
mak4_wifi_level(long rssi)
{
	if (rssi >= 0)
		return -1;
	if (rssi <= -94)
		return 0;
	if (rssi <= -82)
		return 25;
	if (rssi <= -69)
		return 50;
	if (rssi <= -57)
		return 75;
	return 100;
}
