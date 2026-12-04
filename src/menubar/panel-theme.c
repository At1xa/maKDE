#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "panel-theme.h"

static char *
trim(char *s)
{
	char *end;

	while (*s && isspace((unsigned char)*s))
		s++;
	end = s + strlen(s);
	while (end > s && isspace((unsigned char)end[-1]))
		*--end = '\0';
	return s;
}

/* KConfig's readEntry for bool: true, on, yes or a nonzero number. */
static int
truth(const char *value)
{
	return !strcasecmp(value, "true") || !strcasecmp(value, "on") ||
	       !strcasecmp(value, "yes") ||
	       (value[0] >= '1' && value[0] <= '9');
}

static int
parse_double(const char *value, double *out)
{
	char *end;
	double v;

	if (!*value)
		return 0;
	v = strtod(value, &end);
	if (end == value || *end || !isfinite(v))
		return 0;
	*out = v;
	return 1;
}

struct mak4_panel_theme
mak4_panel_theme_read(const char *dir)
{
	struct mak4_panel_theme theme = { 1, 0, 0, NAN, NAN, NAN };
	char path[1024], line[512], group[64] = "", *p, *end, *key, *value;
	FILE *file;
	double num;

	if (dir)
		snprintf(path, sizeof(path), "%s/plasmarc", dir);
	if (!dir || !(file = fopen(path, "r")))
		return (struct mak4_panel_theme){ 1, 1, 0, NAN, NAN, NAN };
	while (fgets(line, sizeof(line), file)) {
		line[strcspn(line, "\r\n")] = '\0';
		p = trim(line);
		if (!*p || *p == '#' || *p == ';')
			continue;
		if (*p == '[') {
			if ((end = strchr(p, ']'))) {
				*end = '\0';
				snprintf(group, sizeof(group), "%s",
				         trim(p + 1));
			}
			continue;
		}
		if (!(value = strchr(p, '=')))
			continue;
		*value++ = '\0';
		key = trim(p);
		value = trim(value);
		if (!strcmp(group, "BlurBehindEffect") &&
		    !strcmp(key, "enabled")) {
			theme.blurBehind = truth(value);
		} else if (!strcmp(group, "AdaptiveTransparency") &&
		           !strcmp(key, "enabled")) {
			theme.adaptiveTransparency = truth(value);
		} else if (!strcmp(group, "ContrastEffect")) {
			if (!strcmp(key, "enabled"))
				theme.contrastEnabled = truth(value);
			else if (!strcmp(key, "contrast") &&
			         parse_double(value, &num))
				theme.contrast = num;
			else if (!strcmp(key, "intensity") &&
			         parse_double(value, &num))
				theme.intensity = num;
			else if (!strcmp(key, "saturation") &&
			         parse_double(value, &num))
				theme.saturation = num;
		}
	}
	fclose(file);
	return theme;
}
