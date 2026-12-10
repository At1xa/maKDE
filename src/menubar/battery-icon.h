/* Requires stddef.h and stdio.h. */
static inline void
battery_icon(int present, int percent, int plugged, char *name, size_t size)
{
	int lv = percent >= 95 ? 100 :
	         percent > 5   ? (percent + 5) / 10 * 10 :
	                         0;

	if (!present)
		snprintf(name, size, "battery-missing");
	else
		snprintf(name, size, "battery-%03d%s", lv,
		         plugged ? "-charging" : "");
}
