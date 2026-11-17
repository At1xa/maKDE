/* Authoritative macOS menu bar item catalog, KDE placement and icon mapping.
 */
#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "menubar-items.h"

#define MENUEXTRA_PFX "com.apple.menuextra."
#define CC_CONTROL_PFX "com.apple.menuextra.controlcenter-"
#define ITEM_LEN(a) (sizeof(a) / sizeof((a)[0]))

struct scene_alias {
	const char *suffix;
	const char *id;
};

struct label_alias {
	const char *needle;
	const char *id;
};

struct bundle_alias {
	const char *bundle;
	const char *id;
};

static const struct mkd_menubar_item item_table[] = {
	/* Replaced by native KDE Digital Clock panel applet. */
	{ "clock", MKD_ITEM_CLOCK, MKD_TRAY_CAT_UNKNOWN, "", 0 },

	/* System Tray expander arrow (Plasma ExpanderArrow). */
	{ "controlcenter", MKD_ITEM_TRAY_EXPANDER, MKD_TRAY_CAT_UNKNOWN,
	  "arrow-down", MKD_ITEM_DYNAMIC },

	/* System Tray applets: SystemServices (Focus/Notifications first). */
	{ "focus", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "notification-inactive",
	  MKD_ITEM_NOTIFY_FIRST | MKD_ITEM_OWNER_DYNAMIC |
	          MKD_ITEM_IN_CONTROL_CENTER },
	{ "spotlight", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES, "search",
	  0 },
	{ "siri", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES, "text-speak",
	  0 },
	{ "weather", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "weather-few-clouds", MKD_ITEM_ICON_FIRST | MKD_ITEM_OWNER_DYNAMIC },
	{ "timer", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES, "chronometer",
	  MKD_ITEM_ICON_FIRST | MKD_ITEM_OWNER_DYNAMIC |
	          MKD_ITEM_IN_CONTROL_CENTER },
	{ "userswitcher", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "user-identity",
	  MKD_ITEM_DYNAMIC | MKD_ITEM_ICON_FIRST |
	          MKD_ITEM_IN_CONTROL_CENTER },
	{ "stagemanager", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "user-desktop", MKD_ITEM_IN_CONTROL_CENTER },
	{ "nowplaying", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "media-playback-paused",
	  MKD_ITEM_DYNAMIC | MKD_ITEM_IN_CONTROL_CENTER },
	{ "timemachine", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES, "kup",
	  0 },
	{ "passwords", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "plasmavault", 0 },
	{ "accessibility", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "input-keyboard-virtual-on", MKD_ITEM_IN_CONTROL_CENTER },
	{ "voicecontrol", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "mic-on", MKD_ITEM_OWNER_DYNAMIC | MKD_ITEM_IN_CONTROL_CENTER },
	{ "musicrecognition", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "juk", MKD_ITEM_IN_CONTROL_CENTER },
	{ "shortcuts", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "dialog-scripts", MKD_ITEM_IN_CONTROL_CENTER },
	{ "scriptmenu", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "dialog-scripts", 0 },
	{ "darkmode", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "color-mode-black-white", MKD_ITEM_IN_CONTROL_CENTER },
	{ "nightshift", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "redshift-status-on",
	  MKD_ITEM_OWNER_DYNAMIC | MKD_ITEM_IN_CONTROL_CENTER },
	{ "truetone", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "brightness-high", MKD_ITEM_IN_CONTROL_CENTER },
	{ "screenshot", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "camera-photo", MKD_ITEM_IN_CONTROL_CENTER },
	{ "lockscreen", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "system-lock-screen", MKD_ITEM_IN_CONTROL_CENTER },
	{ "sleep", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "system-suspend", MKD_ITEM_IN_CONTROL_CENTER },
	{ "screensaver", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "preferences-desktop-display", MKD_ITEM_IN_CONTROL_CENTER },
	{ "ringlight", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES,
	  "brightness-high", MKD_ITEM_IN_CONTROL_CENTER },

	/* System Tray applets: Hardware. */
	{ "wifi", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "network-wireless-off",
	  MKD_ITEM_DYNAMIC | MKD_ITEM_IN_CONTROL_CENTER },
	{ "vpn", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE, "network-vpn",
	  0 },
	{ "ppp", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "network-connect", 0 },
	{ "wwan", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "network-mobile-100", 0 },
	{ "bluetooth", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "network-bluetooth-inactive",
	  MKD_ITEM_DYNAMIC | MKD_ITEM_IN_CONTROL_CENTER },
	{ "sound", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "audio-volume-high", MKD_ITEM_DYNAMIC | MKD_ITEM_IN_CONTROL_CENTER },
	{ "hearing", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "audio-headphones", MKD_ITEM_IN_CONTROL_CENTER },
	{ "battery", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "battery-missing", MKD_ITEM_DYNAMIC | MKD_ITEM_IN_CONTROL_CENTER },
	{ "energymode", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "speedometer", MKD_ITEM_DYNAMIC | MKD_ITEM_IN_CONTROL_CENTER },
	{ "display", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "brightness-high", MKD_ITEM_IN_CONTROL_CENTER },
	{ "keyboardbrightness", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "input-keyboard", MKD_ITEM_IN_CONTROL_CENTER },
	{ "screenmirroring", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "preferences-desktop-display", MKD_ITEM_IN_CONTROL_CENTER },
	{ "airdrop", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "kdeconnect-tray", MKD_ITEM_IN_CONTROL_CENTER },
	{ "keyboard", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "input-keyboard", MKD_ITEM_DYNAMIC },
	{ "audiovideo", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "audio-input-microphone",
	  MKD_ITEM_OWNER_DYNAMIC | MKD_ITEM_IN_CONTROL_CENTER },
	{ "facetime", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "camera-video", MKD_ITEM_IN_CONTROL_CENTER },
	{ "eject", MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_HARDWARE,
	  "device-notifier", 0 },
};

static const struct scene_alias scene_aliases[] = {
	{ "accessibility-shortcuts", "accessibility" },
	{ "accessibilityshortcuts", "accessibility" },
	{ "airdrop", "airdrop" },
	{ "airplay", "screenmirroring" },
	{ "airport", "wifi" },
	{ "appleuser", "userswitcher" },
	{ "audiovideo", "audiovideo" },
	{ "audiovideomodule", "audiovideo" },
	{ "battery", "battery" },
	{ "bentobox", "controlcenter" },
	{ "bluetooth", "bluetooth" },
	{ "clock", "clock" },
	{ "controlcenter", "controlcenter" },
	{ "display", "display" },
	{ "dwellcontrol", "accessibility" },
	{ "eject", "eject" },
	{ "energy-mode", "energymode" },
	{ "energymode", "energymode" },
	{ "expresscard", "eject" },
	{ "facetime", "facetime" },
	{ "focus", "focus" },
	{ "focusmode", "focus" },
	{ "focusmodes", "focus" },
	{ "hearing", "hearing" },
	{ "keyboard", "keyboard" },
	{ "keyboard-brightness", "keyboardbrightness" },
	{ "keyboardbrightness", "keyboardbrightness" },
	{ "musicrecognition", "musicrecognition" },
	{ "now-playing", "nowplaying" },
	{ "nowplaying", "nowplaying" },
	{ "passwords", "passwords" },
	{ "ppp", "ppp" },
	{ "pppoe", "ppp" },
	{ "ringlight", "ringlight" },
	{ "safeejectgpu", "eject" },
	{ "screen-mirroring", "screenmirroring" },
	{ "screenmirroring", "screenmirroring" },
	{ "scriptmenu", "scriptmenu" },
	{ "shortcuts", "shortcuts" },
	{ "siri", "siri" },
	{ "sound", "sound" },
	{ "spotlight", "spotlight" },
	{ "stage-manager", "stagemanager" },
	{ "stagemanager", "stagemanager" },
	{ "timemachine", "timemachine" },
	{ "timer", "timer" },
	{ "universalaccess", "accessibility" },
	{ "user", "userswitcher" },
	{ "userswitcher", "userswitcher" },
	{ "voice-control", "voicecontrol" },
	{ "voicecontrol", "voicecontrol" },
	{ "volume", "sound" },
	{ "vpn", "vpn" },
	{ "weather", "weather" },
	{ "wifi", "wifi" },
	{ "wwan", "wwan" },
};

static const struct label_alias control_labels[] = {
	{ "stage manager", "stagemanager" }, { "dark mode", "darkmode" },
	{ "night shift", "nightshift" },     { "true tone", "truetone" },
	{ "capture screen", "screenshot" },  { "screenshot", "screenshot" },
	{ "lock screen", "lockscreen" },     { "screen saver", "screensaver" },
	{ "edge light", "ringlight" },       { "ring light", "ringlight" },
	{ "shortcuts", "shortcuts" },        { "sleep", "sleep" },
};

static const struct bundle_alias bundle_aliases[] = {
	{ "com.apple.TextInputMenuAgent", "keyboard" },
	{ "com.apple.Spotlight", "spotlight" },
	{ "com.apple.Siri", "siri" },
	{ "com.apple.weather.menu", "weather" },
	{ "com.apple.Passwords.MenuBarExtra", "passwords" },
	{ "com.apple.ScriptMenuApp", "scriptmenu" },
	{ "com.apple.DwellControl", "accessibility" },
	{ "com.apple.AccessibilityUIServer", "accessibility" },
	{ "com.apple.ClockAngel", "timer" },
};

static const char *const tray_icon_list[] = {
	"arrow-down",
	"arrow-up",
	"audio-headphones",
	"audio-input-microphone",
	"audio-volume-high",
	"audio-volume-low",
	"audio-volume-medium",
	"audio-volume-muted",
	"backup",
	"battery-missing",
	"battery-profile-performance",
	"battery-profile-powersave",
	"brightness-high",
	"camera-on",
	"camera-photo",
	"camera-video",
	"chronometer",
	"chronometer-pause",
	"chronometer-start",
	"color-mode-black-white",
	"device-notifier",
	"dialog-scripts",
	"input-keyboard",
	"input-keyboard-virtual-on",
	"juk",
	"kdeconnect-tray",
	"kup",
	"media-eject",
	"media-playback-paused",
	"media-playback-playing",
	"media-record",
	"mic-off",
	"mic-on",
	"network-bluetooth",
	"network-bluetooth-activated",
	"network-bluetooth-inactive",
	"network-connect",
	"network-disconnect",
	"network-mobile-100",
	"network-vpn",
	"network-wireless-00",
	"network-wireless-connected-25",
	"network-wireless-connected-50",
	"network-wireless-connected-75",
	"network-wireless-connected-100",
	"network-wireless-disconnected",
	"network-wireless-off",
	"notification-active",
	"notification-disabled",
	"notification-inactive",
	"plasmavault",
	"preferences-desktop-display",
	"redshift-status-off",
	"redshift-status-on",
	"search",
	"speedometer",
	"system-lock-screen",
	"system-suspend",
	"text-speak",
	"user-desktop",
	"user-identity",
	"weather-clear",
	"weather-clear-night",
	"weather-clear-wind",
	"weather-clear-wind-night",
	"weather-clouds",
	"weather-clouds-night",
	"weather-clouds-wind",
	"weather-clouds-wind-night",
	"weather-few-clouds",
	"weather-few-clouds-night",
	"weather-few-clouds-wind",
	"weather-few-clouds-wind-night",
	"weather-fog",
	"weather-freezing-rain",
	"weather-freezing-rain-day",
	"weather-freezing-rain-night",
	"weather-hail",
	"weather-many-clouds",
	"weather-many-clouds-wind",
	"weather-mist",
	"weather-none-available",
	"weather-overcast",
	"weather-overcast-wind",
	"weather-showers",
	"weather-showers-day",
	"weather-showers-night",
	"weather-showers-scattered",
	"weather-showers-scattered-day",
	"weather-showers-scattered-night",
	"weather-showers-scattered-storm",
	"weather-showers-scattered-storm-day",
	"weather-showers-scattered-storm-night",
	"weather-snow",
	"weather-snow-day",
	"weather-snow-night",
	"weather-snow-rain",
	"weather-snow-scattered",
	"weather-snow-scattered-day",
	"weather-snow-scattered-night",
	"weather-storm",
	"weather-storm-day",
	"weather-storm-night",
	"window-list",
};

static int
has_ci(const char *hay, const char *needle)
{
	return hay && needle && *hay && *needle &&
	       strcasestr(hay, needle) != 0;
}

static const struct mkd_menubar_item *
find_alias(const char *name)
{
	size_t i;

	if (!name || !*name)
		return NULL;
	for (i = 0; i < ITEM_LEN(scene_aliases); i++)
		if (!strcasecmp(scene_aliases[i].suffix, name))
			return mkd_menubar_item_find(scene_aliases[i].id);
	return NULL;
}

const struct mkd_menubar_item *
mkd_menubar_items(size_t *count)
{
	if (count)
		*count = ITEM_LEN(item_table);
	return item_table;
}

const struct mkd_menubar_item *
mkd_menubar_item_find(const char *id)
{
	size_t i;

	if (!id || !*id)
		return NULL;
	for (i = 0; i < ITEM_LEN(item_table); i++)
		if (!strcmp(item_table[i].id, id))
			return &item_table[i];
	return NULL;
}

const struct mkd_menubar_item *
mkd_menubar_item_from_scene(const char *scene, const char *label)
{
	const char *sfx;
	size_t i;

	if (!scene || strncmp(scene, MENUEXTRA_PFX, sizeof(MENUEXTRA_PFX) - 1))
		return NULL;
	if (!strncmp(scene, CC_CONTROL_PFX, sizeof(CC_CONTROL_PFX) - 1)) {
		if (label && *label) {
			for (i = 0; i < ITEM_LEN(control_labels); i++)
				if (has_ci(label, control_labels[i].needle))
					return mkd_menubar_item_find(
						control_labels[i].id);
		}
		return NULL;
	}
	sfx = scene + sizeof(MENUEXTRA_PFX) - 1;
	return find_alias(sfx);
}

const struct mkd_menubar_item *
mkd_menubar_item_from_status(const char *bundle, const char *autosave,
                             const char *title, const char *label)
{
	const struct mkd_menubar_item *it;
	size_t i;

	if (autosave && *autosave) {
		if ((it = mkd_menubar_item_from_scene(autosave, label)))
			return it;
		if (!strcasecmp(autosave, "SIRI_MENU"))
			return mkd_menubar_item_find("siri");
		if (bundle &&
		    !strcasecmp(bundle, "com.apple.systemuiserver") &&
		    (it = find_alias(autosave)))
			return it;
		if (bundle && !strcasecmp(bundle, "com.apple.controlcenter") &&
		    (it = find_alias(autosave)))
			return it;
	}
	if (bundle && !strcasecmp(bundle, "com.apple.campo")) {
		if (has_ci(title, "spotlight") || has_ci(label, "spotlight") ||
		    has_ci(label, "search"))
			return mkd_menubar_item_find("spotlight");
		if (has_ci(title, "siri") || has_ci(label, "siri"))
			return mkd_menubar_item_find("siri");
		return mkd_menubar_item_find("spotlight");
	}
	if (bundle && !strcasecmp(bundle, "com.apple.systemuiserver")) {
		if (has_ci(title, "siri") || has_ci(label, "siri"))
			return mkd_menubar_item_find("siri");
		if (has_ci(title, "time machine") ||
		    has_ci(label, "time machine"))
			return mkd_menubar_item_find("timemachine");
		if (has_ci(title, "vpn") || has_ci(label, "vpn"))
			return mkd_menubar_item_find("vpn");
		if (has_ci(title, "eject") || has_ci(label, "eject"))
			return mkd_menubar_item_find("eject");
	}
	if (bundle && *bundle) {
		for (i = 0; i < ITEM_LEN(bundle_aliases); i++)
			if (!strcasecmp(bundle_aliases[i].bundle, bundle))
				return mkd_menubar_item_find(
					bundle_aliases[i].id);
	}
	return NULL;
}

int
mkd_menubar_item_icon_first(const char *id)
{
	const struct mkd_menubar_item *it = mkd_menubar_item_find(id);

	return it && (it->flags & MKD_ITEM_ICON_FIRST) != 0;
}

int
mkd_menubar_item_evict_tier(const char *id)
{
	const struct mkd_menubar_item *it = mkd_menubar_item_find(id);

	if (!it)
		return 2;
	if (it->placement == MKD_ITEM_TRAY_EXPANDER)
		return -1;
	return (it->flags & MKD_ITEM_IN_CONTROL_CENTER) ? 0 : 1;
}

const char *
mkd_menubar_focus_icon(const char *label, const char *value)
{
	if (has_ci(value, "on") || has_ci(value, "active") ||
	    has_ci(value, "enabled") || has_ci(label, "do not disturb") ||
	    has_ci(label, "personal") || has_ci(label, "work") ||
	    has_ci(label, "sleep") || has_ci(label, "driving") ||
	    has_ci(label, "reading") || has_ci(label, "gaming") ||
	    has_ci(label, "fitness") || has_ci(label, "mindfulness") ||
	    has_ci(label, "active"))
		return "notification-disabled";
	if (label && *label && strcasecmp(label, "focus") &&
	    !has_ci(label, "off"))
		return "notification-disabled";
	return "notification-inactive";
}

const char *
mkd_menubar_voice_icon(const char *label, const char *value)
{
	if (has_ci(label, "sleeping") || has_ci(value, "sleeping") ||
	    has_ci(label, "off") || has_ci(value, "off"))
		return "mic-off";
	return "mic-on";
}

const char *
mkd_menubar_audiovideo_icon(const char *label, const char *value)
{
	if (has_ci(label, "screen") || has_ci(value, "screen") ||
	    has_ci(label, "recording") || has_ci(value, "recording"))
		return "media-record";
	if (has_ci(label, "camera") || has_ci(value, "camera") ||
	    has_ci(label, "video") || has_ci(value, "video"))
		return "camera-on";
	return "audio-input-microphone";
}

const char *
mkd_menubar_nightshift_icon(const char *label, const char *value)
{
	if (has_ci(label, "off") || has_ci(value, "off"))
		return "redshift-status-off";
	return "redshift-status-on";
}

int
mkd_menubar_timer_label(const char *label, const char *value, char *out,
                        size_t cap)
{
	const char *srcs[2];
	size_t si;

	if (!out || !cap)
		return 0;
	out[0] = '\0';
	srcs[0] = value;
	srcs[1] = label;
	for (si = 0; si < 2; si++) {
		const char *p = srcs[si];

		if (!p)
			continue;
		for (; *p; p++) {
			const char *q;
			int colons = 0;
			size_t len;

			if (!isdigit((unsigned char)*p))
				continue;
			q = p;
			while (isdigit((unsigned char)*q) || *q == ':') {
				if (*q == ':')
					colons++;
				q++;
			}
			len = (size_t)(q - p);
			if (colons > 0 && len >= 4 && len < cap) {
				memcpy(out, p, len);
				out[len] = '\0';
				return 1;
			}
		}
	}
	return 0;
}

int
mkd_menubar_timer_seconds(const char *label, const char *value)
{
	char buf[32];
	const char *p;
	int total = 0, part = 0, parts = 0;

	if (!mkd_menubar_timer_label(label, value, buf, sizeof(buf)))
		return -1;
	for (p = buf; *p; p++) {
		if (*p == ':') {
			total = total * 60 + part;
			part = 0;
			parts++;
		} else if (isdigit((unsigned char)*p)) {
			part = part * 10 + (*p - '0');
		} else {
			return -1;
		}
	}
	return parts > 0 ? total * 60 + part : -1;
}

const char *
mkd_menubar_timer_icon(int seconds, int running)
{
	if (running && seconds > 0)
		return "chronometer-pause";
	return seconds > 0 ? "chronometer-start" : "chronometer";
}

static void
extract_temp(const char *s, char *out, size_t cap)
{
	const char *deg, *start, *end;
	size_t len;

	if (!s || !*s || !out || !cap)
		return;
	if (!(deg = strstr(s, "\xc2\xb0")))
		return;
	start = deg;
	while (start > s && isdigit((unsigned char)start[-1]))
		start--;
	if (start == deg)
		return;
	if (start > s && (start[-1] == '-' || start[-1] == '+'))
		start--;
	else if (start >= s + 3 && !memcmp(start - 3, "\xe2\x88\x92", 3))
		start -= 3;
	end = deg + 2;
	if (*end == 'C' || *end == 'F' || *end == 'c' || *end == 'f')
		end++;
	len = (size_t)(end - start);
	if (len >= cap)
		len = cap - 1;
	memcpy(out, start, len);
	out[len] = '\0';
}

static const char *
weather_icon_for(const char *sym, const char *desc)
{
	int night = has_ci(sym, "moon") || has_ci(desc, "night");
	int wind = has_ci(sym, "wind") || has_ci(desc, "wind") ||
	           has_ci(desc, "breezy") || has_ci(desc, "blustery");

	if (has_ci(sym, "bolt") || has_ci(desc, "thunder") ||
	    has_ci(desc, "storm") || has_ci(desc, "hurricane") ||
	    has_ci(desc, "tornado")) {
		if (has_ci(desc, "scattered") || has_ci(desc, "isolated"))
			return night ? "weather-showers-scattered-storm-"
			               "night" :
			               "weather-showers-scattered-storm-day";
		return night ? "weather-storm-night" : "weather-storm-day";
	}
	if (has_ci(sym, "hail") || has_ci(desc, "hail"))
		return "weather-hail";
	if (has_ci(sym, "sleet") || has_ci(desc, "freezing") ||
	    has_ci(desc, "sleet") || has_ci(desc, "wintry"))
		return night ? "weather-freezing-rain-night" :
		               "weather-freezing-rain-day";
	if (has_ci(desc, "rain") && has_ci(desc, "snow"))
		return "weather-snow-rain";
	if (has_ci(sym, "snow") || has_ci(desc, "snow") ||
	    has_ci(desc, "flurr") || has_ci(desc, "blizzard")) {
		if (has_ci(desc, "scattered") || has_ci(desc, "light") ||
		    has_ci(desc, "flurr"))
			return night ? "weather-snow-scattered-night" :
			               "weather-snow-scattered-day";
		return night ? "weather-snow-night" : "weather-snow-day";
	}
	if (has_ci(sym, "rain") || has_ci(sym, "drizzle") ||
	    has_ci(desc, "rain") || has_ci(desc, "drizzle") ||
	    has_ci(desc, "shower")) {
		if (has_ci(desc, "scattered") || has_ci(desc, "light") ||
		    has_ci(desc, "drizzle") || has_ci(sym, "drizzle"))
			return night ? "weather-showers-scattered-night" :
			               "weather-showers-scattered-day";
		return night ? "weather-showers-night" : "weather-showers-day";
	}
	if (has_ci(sym, "fog") || has_ci(desc, "fog"))
		return "weather-fog";
	if (has_ci(sym, "haze") || has_ci(sym, "smoke") ||
	    has_ci(sym, "dust") || has_ci(desc, "haze") ||
	    has_ci(desc, "mist") || has_ci(desc, "smoke") ||
	    has_ci(desc, "dust"))
		return "weather-mist";
	if (has_ci(desc, "overcast"))
		return wind ? "weather-overcast-wind" : "weather-overcast";
	if (has_ci(desc, "mostly cloudy"))
		return wind ? "weather-many-clouds-wind" :
		              "weather-many-clouds";
	if (has_ci(sym, "cloud.sun") || has_ci(sym, "cloud.moon") ||
	    has_ci(desc, "partly cloudy") || has_ci(desc, "mostly clear") ||
	    has_ci(desc, "mostly sunny") || has_ci(desc, "fair")) {
		if (wind)
			return night ? "weather-few-clouds-wind-night" :
			               "weather-few-clouds-wind";
		return night ? "weather-few-clouds-night" :
		               "weather-few-clouds";
	}
	if (has_ci(sym, "cloud") || has_ci(desc, "cloud")) {
		if (wind)
			return night ? "weather-clouds-wind-night" :
			               "weather-clouds-wind";
		return night ? "weather-clouds-night" : "weather-clouds";
	}
	if (has_ci(sym, "sun") || has_ci(sym, "moon") ||
	    has_ci(desc, "clear") || has_ci(desc, "sunny") ||
	    has_ci(desc, "hot") || has_ci(desc, "frigid")) {
		if (wind)
			return night ? "weather-clear-wind-night" :
			               "weather-clear-wind";
		return night ? "weather-clear-night" : "weather-clear";
	}
	if (wind)
		return night ? "weather-clear-wind-night" :
		               "weather-clear-wind";
	return "weather-few-clouds";
}

void
mkd_menubar_weather_parse(const char *symbol, const char *label,
                          const char *value, char *icon, size_t icap,
                          char *temp, size_t tcap)
{
	const char *desc = label && *label ? label : value;
	const char *ic;

	if (temp && tcap) {
		temp[0] = '\0';
		extract_temp(value, temp, tcap);
		if (!temp[0])
			extract_temp(label, temp, tcap);
	}
	if (icon && icap) {
		ic = (symbol && *symbol) || (desc && *desc) ?
		             weather_icon_for(symbol, desc) :
		             "weather-none-available";
		snprintf(icon, icap, "%s", ic);
	}
}

const char *const *
mkd_menubar_tray_icons(size_t *count)
{
	if (count)
		*count = ITEM_LEN(tray_icon_list);
	return tray_icon_list;
}
