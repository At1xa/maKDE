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

const char *
mak4_wifi_icon(int level)
{
	switch (level) {
	case -2: return "network-wireless-off";
	case 0: return "network-wireless-connected-00";
	case 25: return "network-wireless-connected-25";
	case 50: return "network-wireless-connected-50";
	case 75: return "network-wireless-connected-75";
	case 100: return "network-wireless-connected-100";
	default: return "network-wireless-disconnected";
	}
}
