#ifndef MAK4_PANEL_WINDOW_SPACES_H
#define MAK4_PANEL_WINDOW_SPACES_H

#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * SLSCopySpacesForWindows(main connection, 7, [wid]): the Space ids of
 * window as CFNumbers, empty when it is on none. Returns NULL and logs when
 * SkyLight lacks the symbol or the query fails. The caller releases it.
 */
CFArrayRef mak4_window_spaces(uint32_t window);

#ifdef __cplusplus
}
#endif

#endif
