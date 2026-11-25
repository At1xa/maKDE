#ifndef MAK4_TITLE_CONTROLLER_H
#define MAK4_TITLE_CONTROLLER_H

#include <stddef.h>

int mak4_title_copy_style(const char *root, const char *source_library,
    const char *style_dir, const char *menu_style,
    const char *menu_style_file, char *err, size_t err_cap);

#endif
