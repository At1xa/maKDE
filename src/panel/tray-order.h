#ifndef MAK4_TRAY_ORDER_H
#define MAK4_TRAY_ORDER_H

#include <stddef.h>

struct Mak4TraySlot {
	double x, y, width, height;
};

#ifdef __cplusplus
extern "C" {
#endif
double mak4_tray_order(struct Mak4TraySlot *slots, size_t count, size_t tail);
#ifdef __cplusplus
}
#endif
#endif
