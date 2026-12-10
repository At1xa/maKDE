static inline int
mak4_wifi_level(long rssi)
{
	return rssi >= 0   ? -1 :
	       rssi <= -94 ? 0 :
	       rssi <= -82 ? 25 :
	       rssi <= -69 ? 50 :
	       rssi <= -57 ? 75 :
	                     100;
}

static inline const char *
mak4_wifi_icon(int level)
{
	static const char *const ic[5] = {
		"network-wireless-connected-00",
		"network-wireless-connected-25",
		"network-wireless-connected-50",
		"network-wireless-connected-75",
		"network-wireless-connected-100",
	};

	if (level == -2)
		return "network-wireless-off";
	return level >= 0 && level <= 100 && !(level % 25) ?
	               ic[level / 25] :
	               "network-wireless-disconnected";
}
