/*
 * Changes the main display to another mode with a different point size for
 * this login session, runs COMMAND, and restores the original mode, also on
 * SIGINT or SIGTERM. Exits with COMMAND's status, or 1 when no other usable
 * mode exists or the change fails.
 * Usage: display-mode-probe SECONDS COMMAND [ARG...]
 */
#include <ApplicationServices/ApplicationServices.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static CGDirectDisplayID display;
static CGDisplayModeRef original;

static int
apply(CGDisplayModeRef mode)
{
	CGDisplayConfigRef config;

	if (CGBeginDisplayConfiguration(&config))
		return -1;
	if (CGConfigureDisplayWithDisplayMode(config, display, mode, NULL)) {
		CGCancelDisplayConfiguration(config);
		return -1;
	}
	return CGCompleteDisplayConfiguration(config, kCGConfigureForSession) ?
	    -1 : 0;
}

static void
restore(int sig)
{
	apply(original);
	if (sig)
		_exit(128 + sig);
}

/* A usable mode whose point width differs from the original's, nearest first. */
static CGDisplayModeRef
other(void)
{
	CFDictionaryRef options;
	CFArrayRef modes;
	CGDisplayModeRef best = NULL, mode;
	const void *keys[] = {kCGDisplayShowDuplicateLowResolutionModes};
	const void *values[] = {kCFBooleanTrue};
	size_t width = CGDisplayModeGetWidth(original), d, bestd = 0;
	CFIndex i;

	options = CFDictionaryCreate(NULL, keys, values, 1,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	modes = CGDisplayCopyAllDisplayModes(display, options);
	CFRelease(options);
	if (!modes)
		return NULL;
	for (i = 0; i < CFArrayGetCount(modes); i++) {
		mode = (CGDisplayModeRef)CFArrayGetValueAtIndex(modes, i);
		if (!CGDisplayModeIsUsableForDesktopGUI(mode) ||
		    CGDisplayModeGetWidth(mode) == width ||
		    CGDisplayModeGetRefreshRate(mode) !=
		    CGDisplayModeGetRefreshRate(original))
			continue;
		d = CGDisplayModeGetWidth(mode) > width ?
		    CGDisplayModeGetWidth(mode) - width :
		    width - CGDisplayModeGetWidth(mode);
		if (!best || d < bestd) {
			best = mode;
			bestd = d;
		}
	}
	if (best)
		CGDisplayModeRetain(best);
	CFRelease(modes);
	return best;
}

int
main(int argc, char **argv)
{
	CGDisplayModeRef mode;
	pid_t pid;
	int status = 1;

	if (argc < 3) {
		fputs("usage: display-mode-probe SECONDS COMMAND [ARG...]\n",
		    stderr);
		return 2;
	}
	display = CGMainDisplayID();
	original = CGDisplayCopyDisplayMode(display);
	if (!original || !(mode = other())) {
		fputs("display-mode-probe: no other usable mode\n", stderr);
		return 1;
	}
	signal(SIGINT, restore);
	signal(SIGTERM, restore);
	printf("mode %zux%zu -> %zux%zu\n", CGDisplayModeGetWidth(original),
	    CGDisplayModeGetHeight(original), CGDisplayModeGetWidth(mode),
	    CGDisplayModeGetHeight(mode));
	fflush(stdout);
	if (apply(mode)) {
		fputs("display-mode-probe: mode change failed\n", stderr);
		restore(0);
		return 1;
	}
	sleep((unsigned)atoi(argv[1]));
	if ((pid = fork()) == 0) {
		execvp(argv[2], argv + 2);
		_exit(127);
	}
	if (pid > 0 && waitpid(pid, &status, 0) == pid)
		status = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
	restore(0);
	printf("mode restored %zux%zu\n",
	    CGDisplayModeGetWidth(CGDisplayCopyDisplayMode(display)),
	    CGDisplayModeGetHeight(CGDisplayCopyDisplayMode(display)));
	return status;
}
