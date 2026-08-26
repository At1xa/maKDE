/*
 * Live, with the installed panel on: check the current retirement boundary.
 * WindowServer has no Menubar output, no status-item window is on screen,
 * and Control Centre keeps only its retired, unregistered clock window.
 * --complete rejects remaining layer-25 candidates, off screen too.
 * Usage: panel-retirement-test LIBEXEC [--complete]
 */
#include <ApplicationServices/ApplicationServices.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, \
                    #e); \
                exit(1); \
        } \
} while (0)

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

	return value && CFStringGetCString(value, text, sizeof(text),
	    kCFStringEncodingUTF8) && !strcmp(text, name);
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
	    "'%s/build/menubar-status' '%s' status --pid %d 2>&1", libexec,
	    libexec, owner);
	if (!(output = popen(command, "r")))
		return -1;
	while (fgets(line, sizeof(line), output))
		if ((field = strstr(line, "retiredClocks=")))
			value = atoi(field + strlen("retiredClocks="));
	pclose(output);
	return value;
}

int
main(int argc, char **argv)
{
	CFArrayRef windows;
	CFDictionaryRef window;
	CFBooleanRef onscreen;
	CFIndex i;
	int controlcentre, layer, owner, outputs = 0, shown = 0, kept = 0;
	int complete, slots = 0;

	if (argc < 2 || argc > 3 ||
	    (argc == 3 && strcmp(argv[2], "--complete"))) {
		fputs("usage: panel-retirement-test LIBEXEC [--complete]\n",
		    stderr);
		return 2;
	}
	complete = argc == 3;
	CHECK(pid("panel-items"));
	CHECK((controlcentre = pid("ControlCenter")));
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
		if (layer == 25 && onscreen && CFBooleanGetValue(onscreen))
			shown++;
		if (layer == 25 && owner == controlcentre)
			kept++;
		if (layer == 25) {
			slots++;
			if (complete)
				printf("layer25Candidate=%d owner=%d "
				    "onscreen=%d\n",
				    integer(window, kCGWindowNumber), owner,
				    onscreen && CFBooleanGetValue(onscreen));
		}
	}
	CFRelease(windows);
	printf("menubarOutputs=%d shownStatusWindows=%d "
	    "controlCentreStatusWindows=%d layer25Candidates=%d\n",
	    outputs, shown, kept, slots);
	CHECK(outputs == 0);
	CHECK(shown == 0);
	if (complete) {
		CHECK(slots == 0);
		puts("PASS: no menu output or layer-25 candidate "
		    "in any Space.");
		puts("Producer and restoration checks are still required.");
		return 0;
	}
	CHECK(kept <= 1);
	CHECK(retiredclocks(argv[1], controlcentre) == 1);
	puts("PASS: current retirement boundary; no Menubar output or "
	    "on-screen status window. Off-screen windows remain permitted.");
	return 0;
}
