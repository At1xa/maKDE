#ifndef MAK4_PANEL_SERVER_SETTINGS_H
#define MAK4_PANEL_SERVER_SETTINGS_H

#ifdef __cplusplus
extern "C" {
#endif
int mak4_panel_server_settings(const char *command, const char *root);
int mak4_panel_settings_values(void *config, int need_reserve, long *reserve,
    long rgb[3], int blur[3]);
#ifdef __cplusplus
}
#endif

#endif
