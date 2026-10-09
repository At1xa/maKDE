#include <ApplicationServices/ApplicationServices.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(e) do { if (!(e)) { fprintf(stderr, "%s:%d: %s\n", \
    __FILE__, __LINE__, #e); exit(1); } } while (0)

struct output {
	unsigned window;
	unsigned long long space;
	CGRect frame;
	int found, shown;
};

static char *
request(int message)
{
	CFMessagePortRef host;
	CFDataRef reply = NULL;
	char *text;
	CFIndex length;

	host = CFMessagePortCreateRemote(NULL, CFSTR("org.mak4.panel.host"));
	CHECK(host);
	CHECK(CFMessagePortSendRequest(host, message, NULL, .5, .5,
	    kCFRunLoopDefaultMode, &reply) == kCFMessagePortSuccess && reply);
	length = CFDataGetLength(reply);
	text = malloc((size_t)length + 1);
	CHECK(text);
	memcpy(text, CFDataGetBytePtr(reply), (size_t)length);
	text[length] = 0;
	CFRelease(reply);
	CFRelease(host);
	return text;
}

static int
integer(CFDictionaryRef window, CFStringRef key)
{
	CFNumberRef number = CFDictionaryGetValue(window, key);
	int value = 0;

	CHECK(number && CFNumberGetValue(number, kCFNumberIntType, &value));
	return value;
}

int
main(int argc, char **argv)
{
	char *status, *windows, *line, *next, *at;
	struct output *outputs;
	CFArrayRef listed;
	CFDictionaryRef window;
	CFBooleanRef shown;
	CFIndex i;
	size_t count = 0, capacity = 1, j, k, matched;
	size_t frames = 0, allocations = 0, compositions = 0;
	unsigned display, id, layers, tray, raster, applets, rejects;
	unsigned long long space, wall, parent;
	int pid, front, overview, visible, current = 0, fullscreen, active = 0;
	int fallback = argc == 2 && !strcmp(argv[1], "--fallback");
	double x, y, width = 0, height, panelheight = 0;
	double tx, ty, tw, th, menu, statuswidth, right;
	double primary = CGDisplayBounds(CGMainDisplayID()).size.height;
	CGRect frame;

	CHECK(argc == 1 || fallback);
	visible = 0;
	status = request(1);
	windows = request(3);
	CHECK(sscanf(status, "PASS: panel host replies; pid=%d space=%llu "
	    "front=%d overview=%d", &pid, &space, &front, &overview) == 4);
	CHECK(pid > 0 && front > 0 && !overview);
	for (at = windows; *at; at++)
		capacity += *at == '\n';
	outputs = calloc(capacity, sizeof(*outputs));
	CHECK(outputs);
	for (line = windows; line && *line; line = next) {
		next = strchr(line, '\n');
		if (next) next++;
		if (sscanf(line, "%u %llu", &id, &parent) != 2)
			continue;
		CHECK(id && parent);
		for (j = 0; j < count; j++)
			CHECK(outputs[j].window != id);
		outputs[count].window = id;
		outputs[count++].space = parent;
	}
	CHECK(count > 0);
	listed = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	    kCGNullWindowID);
	CHECK(listed);
	for (i = 0; i < CFArrayGetCount(listed); i++) {
		window = CFArrayGetValueAtIndex(listed, i);
		if (integer(window, kCGWindowOwnerPID) != pid ||
		    integer(window, kCGWindowLayer) !=
		    CGWindowLevelForKey(kCGStatusWindowLevelKey) + 1)
			continue;
		id = (unsigned)integer(window, kCGWindowNumber);
		for (j = 0; j < count && outputs[j].window != id; j++)
			;
		CHECK(j < count);
		CHECK(CGRectMakeWithDictionaryRepresentation(
		    CFDictionaryGetValue(window, kCGWindowBounds), &frame));
		CHECK(frame.size.width > 0 && frame.size.height > 0);
		outputs[j].frame = frame;
		outputs[j].found = 1;
		shown = CFDictionaryGetValue(window, kCGWindowIsOnscreen);
		outputs[j].shown = shown && CFBooleanGetValue(shown);
	}
	for (line = status; line && *line; line = next) {
		next = strchr(line, '\n');
		if (next) next++;
		if (sscanf(line, " display=%u space=%llu visible=%d "
		    "onSpace=%d fullscreen=%d wall=%llu "
		    "frame={{%lf, %lf}, {%lf, %lf}}", &display, &space,
		    &visible, &current, &fullscreen, &wall, &x, &y, &width,
		    &height) == 10) {
			CHECK(display && space && width > 0 && height > 0);
			frames++;
			active += current;
			matched = 0;
			for (k = 0; k < count; k++) {
				if (outputs[k].space != space)
					continue;
				if (!visible && !outputs[k].found) {
					matched++;
					continue;
				}
				frame = outputs[k].frame;
				if (!outputs[k].found ||
				    fabs(frame.origin.x - x) >= 1 ||
				    fabs(frame.origin.y -
				    (primary - y - height)) >= 1 ||
				    fabs(frame.size.width - width) >= 1 ||
				    fabs(frame.size.height - height) >= 1)
					continue;
				if (current)
					CHECK(outputs[k].shown == visible);
				matched++;
			}
			CHECK(matched == 1);
			if (current && !fullscreen)
				CHECK(visible);
		}
		if ((at = strstr(line, "panelHeight=")) && at <
		    (next ? next : line + strlen(line))) {
			CHECK(sscanf(at, "panelHeight=%lf",
			    &panelheight) == 1);
			CHECK(panelheight > 0);
		}
		if (sscanf(line, " trayLayers=%u rasterLayers=%u "
		    "appletLayers=%u pixelRejects=%u menuLayers=%u", &tray,
		    &raster, &applets, &rejects, &layers) == 5) {
			compositions++;
			CHECK(layers <= 1 && raster <= tray &&
			    applets <= tray);
			if (fallback && current)
				CHECK(layers == 0);
		}
		if (sscanf(line, " tasks={{%lf, %lf}, {%lf, %lf}} "
		    "menuStart=%lf statusWidth=%lf trayRight=%lf", &tx, &ty,
		    &tw, &th, &menu, &statuswidth, &right) == 7) {
			allocations++;
			CHECK(th == panelheight && tx >= 0 && tw > 0);
			CHECK(menu >= tx + tw && menu <= right);
			CHECK(statuswidth >= 0 && right <= width);
		}
	}
	CHECK(active > 0);
	CHECK(frames == count && allocations == count &&
	    compositions == count);
	printf("PASS: installed panel owns exactly %zu declared outputs; "
	    "WindowServer frames, task/menu/tray allocation and "
	    "current visibility agree%s\n", count,
	    fallback ? "; current menu uses AX fallback" : "");
	CFRelease(listed);
	free(outputs);
	free(windows);
	free(status);
	return 0;
}
