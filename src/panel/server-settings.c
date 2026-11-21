#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

#include "server-settings.h"
#include "../objc.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/surface.h"

int
mak4_panel_server_settings(const char *command, const char *root)
{
	id config;
	long rgb[3], bar;
	int settings, blur[3], result;

	settings = !strcmp(command, "server-settings");
	if (!settings && strcmp(command, "background") &&
	    strcmp(command, "bar") && strcmp(command, "blur"))
		return -1;
	config = mak4_surface_configuration(STR(root), 0);
	result = mak4_panel_settings_values(config, rgb, &bar, blur);
	if (result)
		return result;
	if (settings)
		printf("outputs-retire %ld %ld %ld %ld\n", rgb[0], rgb[1],
		    rgb[2], bar);
	else if (!strcmp(command, "background"))
		printf("%ld %ld %ld\n", rgb[0], rgb[1], rgb[2]);
	else if (!strcmp(command, "bar"))
		printf("%ld\n", bar);
	if (settings || !strcmp(command, "blur")) {
		if (settings && !blur[0])
			puts("kawase-off");
		else
			printf("%s%d %d %d\n", settings ? "kawase-on " : "",
			    blur[0], blur[1], blur[2]);
	}
	return ferror(stdout) ? 1 : 0;
}
