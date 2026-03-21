#ifndef MAK4_IMPORT_PAGE_H
#define MAK4_IMPORT_PAGE_H

#include <mach/mach.h>

#ifdef __cplusplus
extern "C" {
#endif
/* Writes value into a read-only import slot by remapping its page. */
kern_return_t import_page_write(void **slot, void *value);
#ifdef __cplusplus
}
#endif
#endif
