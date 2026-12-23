typedef struct TrayCell TrayCell;
typedef void (*TrayStateChanged)(const char *, const char *, void *);
enum {
	TRAY_MON_BATTERY = 1U << 0,
	TRAY_MON_BLUETOOTH = 1U << 1,
	TRAY_MON_ENERGYMODE = 1U << 2,
	TRAY_MON_KEYBOARD = 1U << 3,
	TRAY_MON_NOWPLAYING = 1U << 4,
	TRAY_MON_SOUND = 1U << 5,
	TRAY_MON_USERSWITCHER = 1U << 6,
	TRAY_MON_WIFI = 1U << 7,
	TRAY_MON_ALL = 0xffU
};
int tray_applets_known(const char *);
int tray_applets_monitored(const char *);
int tray_applets_active(const char *);
unsigned tray_applet_mon_bit(const char *);
void tray_applets_watch(const char *, void (*)(void *), void *);
void tray_applets_watch_mask(const char *, unsigned, void (*)(void *), void *);
void tray_applets_set_wanted(unsigned);
void tray_applets_pause(void);
void tray_applets_resume(void);
void tray_applets_unwatch(void);
TrayCell *tray_cell_new(void);
void tray_cell_free(TrayCell *);
CGImageRef tray_cell_draw(TrayCell *, const char *, const char *, const char *,
                          double, double, double, int,
                          CGColorRef) CF_RETURNS_RETAINED;
CGImageRef tray_cell_draw_sized(TrayCell *, const char *, const char *,
                                const char *, double, double, double, double,
                                int, CGColorRef) CF_RETURNS_RETAINED;
const char *tray_cell_icon(const TrayCell *);
void tray_art_root(const char *);
CGImageRef tray_art(const char *, int, int);
CGImageRef tray_art_create_cell(double, double, double, CGImageRef,
                                const char *, CGColorRef) CF_RETURNS_RETAINED;
CGImageRef tray_art_create_cell_ordered(double, double, double, CGImageRef,
                                        const char *, CGColorRef,
                                        int) CF_RETURNS_RETAINED;
double tray_art_measure_width(const char *, const char *, double);
void tray_expander_show(void *, double, double, double, int, int);
void tray_expander_show_sized(void *, double, double, double, double, int,
                              int);
void tray_expander_clear(void *);
void tray_battery_read(char *, size_t, char *, size_t);
void tray_battery_start(TrayStateChanged, void *);
void tray_battery_stop(void);
const char *tray_energy_icon(int);
void tray_energy_start(TrayStateChanged, void *);
void tray_energy_stop(void);
void tray_user_format(int, const char *, const char *, char *, size_t, char *,
                      size_t);
void tray_user_start(TrayStateChanged, void *);
void tray_user_stop(void);
CFArrayRef tray_keyboard_sources(void);
void tray_keyboard_trim_cache(void);
size_t tray_keyboard_count(void);
void tray_keyboard_format(size_t, const char *, char *, size_t, char *,
                          size_t);
void tray_keyboard_read(char *, size_t, char *, size_t);
void tray_keyboard_display(char *, size_t, char *, size_t);
void tray_keyboard_start(TrayStateChanged, void *);
void tray_keyboard_stop(void);
const char *tray_playing_icon(int);
void tray_playing_start(TrayStateChanged, void *);
void tray_playing_stop(void);
const char *tray_sound_icon(int, double);
void tray_sound_start(TrayStateChanged, void *);
void tray_sound_stop(void);
void tray_wifi_start(TrayStateChanged, void *);
void tray_wifi_stop(void);
void tray_bt_start(TrayStateChanged, void *);
void tray_bt_stop(void);
void tray_radios_start(TrayStateChanged, void *, TrayStateChanged, void *);
void tray_radios_stop(void);
void mkd_tray_applets_trim_caches(void);
int tray_applet_state(const char *, const char **, const char **);
