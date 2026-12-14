typedef enum {
	MAK4DockActionOpen = 0,
	MAK4DockActionReveal = 1
} MAK4DockAction;
Class mak4_dock_items_class(void);
id mak4_dock_items_create(void);
struct CGImage *mak4_isicon_image(id icon, double pt, double scale);
