/* Internal interface for MKDPanelClockView (shared by preview.c).
 * Requires objc/runtime.h, stdint.h, clock.h. */

Class mkd_panel_clock_view_class(void);
void mkd_clock_view_setup(id view, struct mkd_clock_renderer *renderer,
                          double scale);
void mkd_clock_view_set_renderer(id view, struct mkd_clock_renderer *renderer);
void mkd_clock_view_set_scale(id view, double scale);
double mkd_clock_view_scale(id view);
void mkd_clock_view_bump(id view);
uint64_t mkd_clock_view_id(id view);
unsigned long mkd_clock_view_rev(id view);
void mkd_clock_view_trim_caches(void);
