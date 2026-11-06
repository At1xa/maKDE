#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "panel-theme.h"

/* KConfig's readEntry for bool: true, on, yes or a nonzero number. */
static int
truth(const char *value)
{
	return !strcasecmp(value, "true") || !strcasecmp(value, "on") ||
	    !strcasecmp(value, "yes") ||
	    (value[0] >= '1' && value[0] <= '9');
}

struct mak4_panel_theme
mak4_panel_theme_read(const char *dir)
{
	struct mak4_panel_theme theme = {1, 0};
	char path[1024], line[512], group[64] = "", *end, *value;
	FILE *file;

	if (dir)
		snprintf(path, sizeof(path), "%s/plasmarc", dir);
	if (!dir || !(file = fopen(path, "r")))
		return (struct mak4_panel_theme){1, 1};
	while (fgets(line, sizeof(line), file)) {
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] == '[') {
			if ((end = strchr(line, ']'))) {
				*end = '\0';
				snprintf(group, sizeof(group), "%s", line + 1);
			}
			continue;
		}
		if (!(value = strchr(line, '=')) || strncmp(line, "enabled", 7) ||
		    value != line + 7)
			continue;
		++value;
		if (!strcmp(group, "BlurBehindEffect"))
			theme.blurBehind = truth(value);
		else if (!strcmp(group, "AdaptiveTransparency"))
			theme.adaptiveTransparency = truth(value);
	}
	fclose(file);
	return theme;
}
