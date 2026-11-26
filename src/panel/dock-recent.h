/* Requires objc/objc.h. */

id mkd_dock_resolve_bookmark(id data);
id mkd_dock_recent_documents(id bundle);
id mkd_dock_recent_cached_names(id urls);
void mkd_dock_recent_trim(void);
void mkd_dock_plugins_set_enabled(int enabled);
int mkd_dock_plugin_helper_main(const char *app_path);
id mkd_dock_plugin_items(id app);
void mkd_dock_login_refresh_async(void);
int mkd_dock_login_item(id app, int set, int on);
