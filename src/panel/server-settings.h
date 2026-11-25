#ifndef MAK4_PANEL_SERVER_SETTINGS_H
#define MAK4_PANEL_SERVER_SETTINGS_H

int mak4_panel_server_settings(const char *command, const char *root);
int mak4_panel_settings_values(void *config, long rgb[3], long *bar,
    int blur[3]);

#endif
