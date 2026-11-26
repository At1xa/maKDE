/* Requires stdint.h, CoreGraphics/CoreGraphics.h, objc/objc.h. */

/* The sources mkd_dock_menu_icon renders a menu image from. */
enum {
	MKD_DOCK_ICON_PATH,
	MKD_DOCK_ICON_FILE,
	MKD_DOCK_ICON_HFS_TYPE,
	MKD_DOCK_ICON_DATA
};

id mkd_dock_menu_icon(int kind, uint32_t hfs, id obj);
CGImageRef mkd_isicon_image(id icon, double pt, double sc);
CGImageRef mkd_icon_render_square(CGImageRef cg, id ns, double pt, double sc,
                                  int keep_aspect, int highlighted);
void mkd_dock_set_item_image(id item, id img);
id mkd_dock_mark_image(int edited);
void mkd_dock_menu_icons_trim(void);
