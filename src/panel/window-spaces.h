#ifndef MAK4_PANEL_WINDOW_SPACES_H
#define MAK4_PANEL_WINDOW_SPACES_H

#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>

/*
 * SLSCopySpacesForWindows(main connection, 7, [wid]): the Space ids of
 * window as CFNumbers, empty when it is on none. Returns NULL and logs when
 * SkyLight lacks the symbol or the query fails. The caller releases it.
 */
CFArrayRef mak4_window_spaces(uint32_t window);
/*
 * SLSCopyWindowsWithOptionsAndTags(main connection, 0, [space], 0x2, &zero,
 * &zero): window IDs on space as CFNumbers, or NULL when SkyLight lacks the
 * symbol or the query fails. The caller releases it.
 */
CFArrayRef mak4_space_window_ids(uint64_t space);

#endif
