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

int mkd_config_file(const char *settings, char *out, size_t cap);
int mkd_theme_dir(const char *settings, char *out, size_t cap);
int mkd_theme_file(const char *settings, const char *name, char *out,
                   size_t cap);

/* Returns 1 if file existed and loaded, 0 if missing (sets *out to an empty
 * mutable dictionary), or -1 on read/parse error (sets errno or message). */
int mkd_json_load_dict(const char *path, CFMutableDictionaryRef *out,
                       char *err, size_t err_cap);
int mkd_json_save_file(const char *path, CFTypeRef value);

int mkd_config_load(const char *settings, CFMutableDictionaryRef *out,
                    char *err, size_t err_cap);
int mkd_config_save(const char *settings, CFDictionaryRef cfg);
int mkd_config_save_path(const char *path, CFDictionaryRef cfg);

int mkd_config_icons_enabled(const char *settings);
int mkd_config_set_icons_enabled(const char *settings, int enabled);
