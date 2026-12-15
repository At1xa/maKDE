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

static char *
capture_argv(char *const argv[])
{
	int p[2];
	pid_t ch;
	char *text = NULL;
	size_t size = 0, used = 0;
	ssize_t n;

	if (pipe(p) < 0)
		return NULL;
	fflush(NULL);
	ch = fork();
	if (ch < 0) {
		close(p[0]);
		close(p[1]);
		return NULL;
	}
	if (!ch) {
		close(p[0]);
		if (dup2(p[1], STDOUT_FILENO) < 0 ||
		    dup2(p[1], STDERR_FILENO) < 0)
			_exit(127);
		close(p[1]);
		execvp(argv[0], argv);
		_exit(127);
	}
	close(p[1]);
	for (;;) {
		char *next;

		if (used + 4096 + 1 > size) {
			size = size ? size * 2 : 8192;
			if (!(next = realloc(text, size))) {
				free(text);
				close(p[0]);
				test_wait_pid(ch);
				return NULL;
			}
			text = next;
		}
		n = read(p[0], text + used, size - used - 1);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		used += (size_t)n;
	}
	close(p[0]);
	if (test_wait_pid(ch) != 0 || !text) {
		free(text);
		return NULL;
	}
	text[used] = '\0';
	return text;
}

static int
pid(const char *name)
{
	char *argv[4] = { "pgrep", "-x", (char *)name, NULL };
	char *output = capture_argv(argv);
	int value = 0;

	if (output && sscanf(output, "%d", &value) != 1)
		value = 0;
	free(output);
	return value;
}

/* The status runtime in Control Centre reports its retired clocks. */
static int
retiredclocks(const char *libexec, int owner)
{
	char binary[1024], owner_s[32];
	char *argv[6] = { binary,  (char *)libexec, "status",
	                  "--pid", owner_s,         NULL };
	const char *field;
	char *output;
	int value = -1;

	snprintf(binary, sizeof(binary), "%s/build/menubar-status", libexec);
	snprintf(owner_s, sizeof(owner_s), "%d", owner);
	if (!(output = capture_argv(argv)))
		return -1;
	if ((field = strstr(output, "retiredClocks=")))
		value = atoi(field + strlen("retiredClocks="));
	free(output);
	return value;
}

/*
 * Whether OWNER's status runtime lists window NUMBER among its status items;
 * an incomplete or unreadable inventory counts as listing it.
 */
static int
statuswindow(const char *libexec, int owner, int number)
{
	char binary[1024], owner_s[32], needle[32];
	char *argv[6] = { binary,  (char *)libexec, "inspect",
	                  "--pid", owner_s,         NULL };
	char *text, *at, next;
	int listed;

	snprintf(binary, sizeof(binary), "%s/build/menubar-status", libexec);
	snprintf(owner_s, sizeof(owner_s), "%d", owner);
	if (!(text = capture_argv(argv)))
		return 1;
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
