#ifndef MKD_PANEL_SERVER_SETTINGS_H
#define MKD_PANEL_SERVER_SETTINGS_H

int mkd_panel_server_settings(const char *command, const char *root);
int mkd_panel_write_server_settings(void *cfg, const char *root,
                                    const char *path);

#endif
