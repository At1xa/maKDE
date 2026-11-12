/* Unified JSON configuration (~/.config/makde/config.json) and theme
 * definitions (~/.config/makde/themes/<name>.json).
 * Requires CoreFoundation/CoreFoundation.h, stddef.h and util.h. */

struct mkd_sb;
CFTypeRef mkd_json_decode(const char *text);
void mkd_json_encode(CFTypeRef value, struct mkd_sb *out, int indent);
CFTypeRef mkd_json_get(CFTypeRef obj, const char *key);
int mkd_json_str(CFTypeRef obj, const char *key, char *out, size_t cap);
int mkd_json_bool(CFTypeRef obj, const char *key, int fallback);
void mkd_json_set_str(CFMutableDictionaryRef dict, const char *key,
                      const char *val);
void mkd_json_set_bool(CFMutableDictionaryRef dict, const char *key, int val);
void mkd_json_set(CFMutableDictionaryRef dict, const char *key, CFTypeRef val);
CFMutableDictionaryRef mkd_json_ensure_dict(CFMutableDictionaryRef parent,
                                            const char *key);
int mkd_json_color_rgb(CFTypeRef v, double rgb[3]);

int mkd_slugify(const char *name, char *out, size_t cap);
int mkd_config_file(const char *settings, char *out, size_t cap);
int mkd_theme_dir(const char *settings, char *out, size_t cap);
int mkd_theme_file(const char *settings, const char *name, char *out,
                   size_t cap);

struct mkd_theme_def {
	char *name, *look_and_feel, *plasma_theme, *color_scheme, *color_file;
	char *icon_theme, *decoration, *accent, *font;
};
void mkd_theme_def_free(struct mkd_theme_def *d);
int mkd_theme_def_load(const char *settings, const char *name,
                       struct mkd_theme_def *out);
int mkd_theme_def_save(const char *settings, const struct mkd_theme_def *def);

/* Returns 1 if file existed and loaded, 0 if missing (sets *out to an empty
 * mutable dictionary), or -1 on read/parse error (sets errno or message). */
int mkd_json_load_dict(const char *path, CFMutableDictionaryRef *out,
                       char *err, size_t err_cap);
int mkd_json_save_file(const char *path, CFTypeRef value);
CFMutableDictionaryRef mkd_config_resolve_section(CFMutableDictionaryRef doc,
                                                  const char *src_path,
                                                  const char *root,
                                                  const char *section);
CFMutableDictionaryRef mkd_config_resolve_panel(CFMutableDictionaryRef doc,
                                                const char *src_path,
                                                const char *root);

int mkd_config_load(const char *settings, CFMutableDictionaryRef *out,
                    char *err, size_t err_cap);
int mkd_config_active_theme(const char *settings, char *name, size_t cap,
                            struct mkd_theme_def *def_out);
int mkd_config_save(const char *settings, CFDictionaryRef cfg);
int mkd_config_save_path(const char *path, CFDictionaryRef cfg);

int mkd_config_icons_enabled(const char *settings);
int mkd_config_set_icons_enabled(const char *settings, int enabled);
int mkd_config_get_dock_path(const char *settings, const char *part_sub,
                             char *out, size_t cap);
int mkd_config_set_dock_path(const char *settings, const char *part_sub,
                             const char *path);

int mkd_setting_is_key(const char *section, const char *key);
int mkd_setting_validate(const char *section, int argc,
                         const char *const *argv, int *is_get_out, char *err,
                         size_t cap);
int mkd_setting_apply(CFMutableDictionaryRef target, const char *section,
                      int argc, const char *const *argv);
int mkd_setting_format(CFDictionaryRef dict, const char *section,
                       const char *key, char *buf, size_t cap);
int mkd_setting_read_file(const char *cfg_path, const char *root,
                          const char *section, const char *key, char *buf,
                          size_t cap);
int mkd_setting_write_file(const char *cfg_path, const char *section, int argc,
                           const char *const *argv, char *err, size_t cap);
