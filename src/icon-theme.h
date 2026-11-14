/* Freedesktop Icon Theme Specification (0.13) loader and single-pass lookup.
 * Prerequisites: <stddef.h>. */

struct icon_theme_store;

struct icon_theme_store *icon_theme_new(void);
void icon_theme_free(struct icon_theme_store *st);
void icon_theme_set_optional(struct icon_theme_store *st, int enable);
void icon_theme_add(struct icon_theme_store *st, const char *dir, int parent);
int icon_theme_load(struct icon_theme_store *st, const char *name);
void icon_theme_finish(struct icon_theme_store *st, int try_oxy_icons);
int icon_theme_lookup(const struct icon_theme_store *st, const char *name,
                      int size, int scale, char *out, size_t cap);
