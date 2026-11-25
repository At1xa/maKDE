#ifndef MAK4_MODULE_ICONS_H
#define MAK4_MODULE_ICONS_H

#include <stddef.h>

#define NMODULEICONS 10

/* name (CLI), Control Center's status item autosave name, theme icon */
typedef struct {
	const char *name, *autosave, *icon;
} ModuleIcon;

extern const ModuleIcon module_icons[NMODULEICONS];
#endif
