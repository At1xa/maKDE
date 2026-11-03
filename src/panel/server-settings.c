#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "server-settings.h"

static id
object(id value, const char *name, id argument)
{
	return ((id (*)(id, SEL, id))objc_msgSend)(value,
	    sel_registerName(name), argument);
}

int
mak4_panel_server_settings(const char *command, const char *root)
{
	const char *path;
	CFStringRef source, directory;
	id data, config;
	long rgb[3], bar;
	int settings, blur[3], result;

	settings = !strcmp(command, "server-settings");
	if (!settings && strcmp(command, "background") &&
	    strcmp(command, "bar") && strcmp(command, "blur"))
		return -1;
	path = getenv("MAK4_MENU_CONFIG");
	if (!path)
		path = "config/panel.json";
	source = CFStringCreateWithCString(NULL, path,
	    kCFStringEncodingUTF8);
	directory = CFStringCreateWithCString(NULL, root,
	    kCFStringEncodingUTF8);
	if (!source || !directory) {
		if (source)
			CFRelease(source);
		if (directory)
			CFRelease(directory);
		return 1;
	}
	data = object((id)objc_getClass("NSData"),
	    "dataWithContentsOfFile:",
	    path[0] == '/' ? (id)source : object((id)directory,
	    "stringByAppendingPathComponent:", (id)source));
	CFRelease(source);
	CFRelease(directory);
	config = data ?
	    ((id (*)(id, SEL, id, unsigned long, id *))objc_msgSend)(
	    (id)objc_getClass("NSJSONSerialization"),
	    sel_registerName("JSONObjectWithData:options:error:"), data, 0,
	    NULL) : nil;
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
