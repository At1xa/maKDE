/* Authoritative catalog of macOS menu bar items, KDE placement and icons.
 * Prerequisites: <stddef.h>. */

enum mkd_item_placement {
	MKD_ITEM_TRAY_SNI = 0,
	MKD_ITEM_TRAY_APPLET = 1,
	MKD_ITEM_TRAY_EXPANDER = 2,
	MKD_ITEM_CLOCK = 3
};

/* Matches Plasma 6 SortedSystemTrayModel s_categoryOrder. */
enum mkd_tray_category {
	MKD_TRAY_CAT_UNKNOWN = 0,
	MKD_TRAY_CAT_APP = 1,
	MKD_TRAY_CAT_COMMS = 2,
	MKD_TRAY_CAT_SERVICES = 3,
	MKD_TRAY_CAT_HARDWARE = 4
};

enum mkd_item_flags {
	MKD_ITEM_DYNAMIC = 1 << 0,
	MKD_ITEM_ICON_FIRST = 1 << 1,
	MKD_ITEM_NOTIFY_FIRST = 1 << 2,
	MKD_ITEM_OWNER_DYNAMIC = 1 << 3,
	MKD_ITEM_IN_CONTROL_CENTER = 1 << 4
};

struct mkd_menubar_item {
	const char *id;
	enum mkd_item_placement placement;
	enum mkd_tray_category category;
	const char *default_icon;
	unsigned flags;
};

const struct mkd_menubar_item *mkd_menubar_items(size_t *count);
const struct mkd_menubar_item *mkd_menubar_item_find(const char *id);
const struct mkd_menubar_item *mkd_menubar_item_from_scene(const char *scene,
                                                           const char *label);
const struct mkd_menubar_item *
mkd_menubar_item_from_status(const char *bundle, const char *autosave,
                             const char *title, const char *label);
int mkd_menubar_item_icon_first(const char *id);
/* Eviction order on panel overflow: -1 never (expander), 0 Control Center
 * items first, 1 standalone macOS extras, 2 third-party applets last. */
int mkd_menubar_item_evict_tier(const char *id);

const char *mkd_menubar_focus_icon(const char *label, const char *value);
const char *mkd_menubar_voice_icon(const char *label, const char *value);
const char *mkd_menubar_audiovideo_icon(const char *label, const char *value);
const char *mkd_menubar_nightshift_icon(const char *label, const char *value);
int mkd_menubar_timer_label(const char *label, const char *value, char *out,
                            size_t cap);
int mkd_menubar_timer_seconds(const char *label, const char *value);
const char *mkd_menubar_timer_icon(int seconds, int running);
void mkd_menubar_weather_parse(const char *symbol, const char *label,
                               const char *value, char *icon, size_t icap,
                               char *temp, size_t tcap);

const char *const *mkd_menubar_tray_icons(size_t *count);
