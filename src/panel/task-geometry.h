#ifndef MAK4_TASK_GEOMETRY_H
#define MAK4_TASK_GEOMETRY_H

/* Task.qml coordinates grow down from the task's top edge. */
struct mak4_task_rect { double x, y, width, height; };
struct mak4_task_icon { double x, y, size; };
struct mak4_task_insets { double left, top, right, bottom; };
struct mak4_task_launcher {
	struct mak4_task_rect item;
	struct mak4_task_icon icon;
};
struct mak4_task_badge_geometry { struct mak4_task_rect badge, mask; };

enum { MAK4_TASK_APPLET_SPACING = 4 };

#ifdef __cplusplus
extern "C" {
#endif
double mak4_task_maximum_width(double height, struct mak4_task_insets margins);
double mak4_task_minimum_width(double height, struct mak4_task_insets margins);
int mak4_task_rounded_icon_size(int size);
struct mak4_task_rect mak4_task_icon_box(double width, double height,
    double minimum, struct mak4_task_insets margins);
struct mak4_task_icon mak4_task_icon(double width, double height,
    double minimum, struct mak4_task_insets margins, double scale);
struct mak4_task_launcher mak4_task_launcher(double height, double inset,
    double scale);
int mak4_task_badge_visible(struct mak4_task_rect box);
double mak4_task_badge_height(struct mak4_task_icon icon);
double mak4_task_badge_width(double height, double content_width);
struct mak4_task_badge_geometry mak4_task_badge_geometry(
    struct mak4_task_rect box, double height, double width);
#ifdef __cplusplus
}
#endif
#endif
