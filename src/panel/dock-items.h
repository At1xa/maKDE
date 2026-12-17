typedef enum {
	MKDDockActionOpen = 0,
	MKDDockActionReveal = 1
} MKDDockAction;
Class mkd_dock_items_class(void);
id mkd_dock_items_create(void);
struct CGImage *mkd_isicon_image(id icon, double pt, double scale);
void mkd_dock_items_trim_caches(void);
void mkd_dock_items_prewarm_running(void);
void mkd_dock_items_prewarm_running_async(void);
