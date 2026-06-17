#ifndef MAK4_ICON_HIGHLIGHT_H
#define MAK4_ICON_HIGHLIGHT_H

/* Requires stddef.h. Kirigami Icon.active uses premultiplied components. */
#ifdef __cplusplus
extern "C" {
#endif
double mak4_icon_component(double value, double alpha, double amount);
void mak4_icon_highlight(unsigned char *rgba, size_t count, double amount);
#ifdef __cplusplus
}
#endif
#endif
