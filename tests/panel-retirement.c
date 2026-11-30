/*
 * Live, with the installed panel on: check the current retirement boundary.
 * WindowServer has no Menubar output, no status-item window is on screen,
 * Control Centre keeps no status window, and its clock is retired.
 * --complete rejects every remaining status window, off screen too: a
 * layer-25 window counts when its owner's own status inventory lists it,
 * since window level alone does not identify a bar producer.
 * Usage: panel-retirement-test LIBEXEC [--complete]
 */
#include "helpers.h"
#include <ApplicationServices/ApplicationServices.h>

static int
integer(CFDictionaryRef window, CFStringRef key)
{
	CFNumberRef number = CFDictionaryGetValue(window, key);
	int value = 0;

	if (number)
		CFNumberGetValue(number, kCFNumberIntType, &value);
	return value;
}

static int
named(CFDictionaryRef window, CFStringRef key, const char *name)
{
	CFStringRef value = CFDictionaryGetValue(window, key);
	char text[128];

	return value &&
	       CFStringGetCString(value, text, sizeof(text),
	                          kCFStringEncodingUTF8) &&
	       !strcmp(text, name);
}

static int
pid(const char *name)
{
	char command[128];
	FILE *output;
	int value = 0;

	snprintf(command, sizeof(command), "pgrep -x %s", name);
	if (!(output = popen(command, "r")))
		return 0;
	if (fscanf(output, "%d", &value) != 1)
		value = 0;
	pclose(output);
	return value;
}

/* The status runtime in Control Centre reports its retired clocks. */
static int
retiredclocks(const char *libexec, int owner)
{
	char command[1024], line[8192];
	const char *field;
	FILE *output;
	int value = -1;

	snprintf(command, sizeof(command),
	         "'%s/build/menubar-status' '%s' status --pid %d 2>&1",
	         libexec, libexec, owner);
	if (!(output = popen(command, "r")))
		return -1;
	while (fgets(line, sizeof(line), output))
		if ((field = strstr(line, "retiredClocks=")))
			value = atoi(field + strlen("retiredClocks="));
	pclose(output);
	return value;
}

/*
 * Whether OWNER's status runtime lists window NUMBER among its status items;
 * an incomplete or unreadable inventory counts as listing it.
 */
static int
statuswindow(const char *libexec, int owner, int number)
{
	char command[1024], needle[32], *text = NULL, *at, next;
	size_t size = 0, used = 0, n;
	FILE *output;
	int listed;

	snprintf(command, sizeof(command),
	         "'%s/build/menubar-status' '%s' inspect --pid %d 2>&1",
	         libexec, libexec, owner);
	if (!(output = popen(command, "r")))
		return 1;
	do {
		if (used + 4096 + 1 > size &&
		    !(text = realloc(text, size = size * 2 + 8192))) {
			pclose(output);
			return 1;
		}
		n = fread(text + used, 1, size - used - 1, output);
		used += n;
	} while (n);
	pclose(output);
	if (!text)
		return 1;
	text[used] = 0;
	/* JSON key order is not fixed: the number ends at ',' or '}'. */
	snprintf(needle, sizeof(needle), "\"window\":%d", number);
	listed = !strstr(text, "\"omittedLogicalItems\":0");
	for (at = text; !listed && (at = strstr(at, needle)); at++) {
		next = at[strlen(needle)];
		listed = next == ',' || next == '}';
	}
	free(text);
	return listed;
}

int
main(int argc, char **argv)
{
	CFArrayRef windows;
	CFDictionaryRef window;
	CFBooleanRef onscreen;
	CFIndex i;
	int controlcentre, menubaragent, layer, owner, complete, slots = 0;
	int outputs = 0, underbelly = 0, agentbars = 0, shown = 0, kept = 0;

	if (argc < 2 || argc > 3 ||
	    (argc == 3 && strcmp(argv[2], "--complete"))) {
		fputs("usage: panel-retirement-test LIBEXEC [--complete]\n",
		      stderr);
		return 2;
	}
	complete = argc == 3;
	CHECK((controlcentre = pid("ControlCenter")));
	menubaragent = pid("MenuBarAgent");
	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	                                     kCGNullWindowID);
	CHECK(windows);
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		window = CFArrayGetValueAtIndex(windows, i);
		layer = integer(window, kCGWindowLayer);
		owner = integer(window, kCGWindowOwnerPID);
		onscreen = CFDictionaryGetValue(window, kCGWindowIsOnscreen);
		if (layer == 24 && named(window, kCGWindowName, "Menubar"))
			outputs++;
		if ((named(window, kCGWindowOwnerName, "Window Server") ||
		     named(window, kCGWindowOwnerName, "WindowServer")) &&
		    named(window, kCGWindowName, "underbelly"))
			underbelly++;
		if (menubaragent && layer == 24 && owner == menubaragent)
			agentbars++;
		if (layer == 25 && onscreen && CFBooleanGetValue(onscreen))
			shown++;
		if (layer == 25 && owner == controlcentre)
			kept++;
		if (layer == 25 && complete) {
			int num = integer(window, kCGWindowNumber);
			int status = statuswindow(argv[1], owner, num);
			int vis = onscreen && CFBooleanGetValue(onscreen);
			slots += status;
			printf("layer25Candidate=%d owner=%d "
			       "onscreen=%d statusWindow=%d\n",
			       num, owner, vis, status);
		}
	}
	CFRelease(windows);
	printf("menubarOutputs=%d underbellyWindows=%d "
	       "menuBarAgentWindows=%d shownStatusWindows=%d "
	       "controlCentreStatusWindows=%d statusWindows=%d\n",
	       outputs, underbelly, agentbars, shown, kept, slots);
	CHECK(outputs == 0 && underbelly == 0 && agentbars == 0 && shown == 0);
	if (complete) {
		CHECK(slots == 0);
		puts("PASS: no menu output or status window in any Space.");
		puts("Producer and restoration checks are still required.");
		return 0;
	}
	CHECK(kept == 0 && retiredclocks(argv[1], controlcentre) == 1);
	puts("PASS: current retirement boundary; no Menubar output, "
	     "no underbelly window, no on-screen status window and no "
	     "Control Centre status window.");
	return 0;
}
