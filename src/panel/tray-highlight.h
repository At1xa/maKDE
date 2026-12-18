/* System Tray active item highlight (Plasma CurrentItemHighLight).
 * Requires CoreGraphics/CoreGraphics.h and objc/runtime.h. */

struct mkd_tray_highlight;

struct mkd_tray_highlight *mkd_tray_highlight_new(id host_layer);
void mkd_tray_highlight_free(struct mkd_tray_highlight *h);
void mkd_tray_highlight_set_theme(struct mkd_tray_highlight *h,
                                  const char *assets_dir, int top,
                                  double scale);
CGRect mkd_tray_highlight_rect(CGRect item_frame, CGRect comp_bounds,
                               double margin_left, double margin_right);
void mkd_tray_highlight_update(struct mkd_tray_highlight *h, CGRect rect,
                               int active, int animate);
id mkd_tray_highlight_layer(const struct mkd_tray_highlight *h);
const char *mkd_tray_highlight_prefix(const struct mkd_tray_highlight *h);
