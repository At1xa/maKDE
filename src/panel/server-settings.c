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

int mak4_panel_server_settings(const char *cmd, const char *root) {
	long rgb[3], bar;
	int settings = !strcmp(cmd, "server-settings"), blur[3], res;
	if (!settings && strcmp(cmd, "background") && strcmp(cmd, "bar") && strcmp(cmd, "blur")) return -1;
	if ((res = mak4_panel_settings_values(mak4_surface_configuration(STR(root), 0), rgb, &bar, blur))) return res;
	if (settings) printf("outputs-retire %ld %ld %ld %ld\n", rgb[0], rgb[1], rgb[2], bar);
	else if (!strcmp(cmd, "background")) printf("%ld %ld %ld\n", rgb[0], rgb[1], rgb[2]);
	else if (!strcmp(cmd, "bar")) printf("%ld\n", bar);
	if (settings || !strcmp(cmd, "blur")) printf("%s%d %d %d\n", settings ? "kawase-on " : "", blur[0], blur[1], blur[2]);
	return ferror(stdout) ? 1 : 0;
}
