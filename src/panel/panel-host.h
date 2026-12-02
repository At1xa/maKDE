/*
 * Requires objc/runtime.h and stdint.h.
 */
Class mkd_panel_host_class(void);
void *mkd_panel_host_field(id host, const char *name);
void mkd_panel_host_set_clock(double (*fn)(void));
void mkd_panel_host_set_reveal_reader(double (*fn)(uint64_t space,
                                                   int refresh));
void mkd_panel_host_fire_floating_watchdog(id host);
void mkd_panel_host_tick_bottom_reveal(id host);
int runIntegratedPanel(id, double, int);
int panelHostStatus(int, id);
