#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <notify.h>
#include <spawn.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static int
outputless(void)
{
	CFArrayRef windows;
	CFDictionaryRef window;
	CFTypeRef level, name;
	CFIndex i;
	int layer, outputs = 0;

	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	    kCGNullWindowID);
	if (!windows)
		return 0;
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		window = CFArrayGetValueAtIndex(windows, i);
		level = CFDictionaryGetValue(window, kCGWindowLayer);
		name = CFDictionaryGetValue(window, kCGWindowName);
		if (level && CFNumberGetValue(level, kCFNumberIntType,
		    &layer) &&
		    layer == 24 && name && CFEqual(name, CFSTR("Menubar")))
			outputs++;
	}
	CFRelease(windows);
	printf("nativeMenuOutputs=%d\n", outputs);
	return outputs == 0;
}

int
main(int argc, char **argv)
{
	dispatch_queue_t queue;
	__block unsigned received = 0, total = 0;
	pid_t child, waited;
	int token, status, error;

	if (argc < 2) {
		fputs("usage: reveal-recipient-probe COMMAND [ARG ...]\n",
		    stderr);
		return 2;
	}
	if (!outputless())
		return 1;
	queue = dispatch_queue_create("mak4.reveal-recipient-probe", NULL);
	error = notify_register_dispatch("org.mak4.panel.reveal", &token,
	    queue, ^(int value) {
		(void)value;
		received++;
	    });
	if (error != NOTIFY_STATUS_OK) {
		fprintf(stderr, "reveal-recipient-probe: register: %d\n",
		    error);
		dispatch_release(queue);
		return 1;
	}
	/* The observer has no AppKit window or fullscreen tile connection. */
	printf("revealRecipient=%d windowless=1\n", getpid());
	fflush(stdout);
	error = posix_spawnp(&child, argv[1], NULL, NULL, argv + 1, environ);
	if (error) {
		fprintf(stderr, "reveal-recipient-probe: spawn: %d\n", error);
		status = 1;
	} else {
		do {
			waited = waitpid(child, &status, 0);
		} while (waited < 0 && errno == EINTR);
		status = waited == child && WIFEXITED(status) ?
		    WEXITSTATUS(status) : 1;
	}
	notify_cancel(token);
	dispatch_sync(queue, ^{
		total = received;
		printf("revealNotifications=%u\n", received);
		if (!received)
			fputs("FAIL: non-tile recipient received no reveal "
			    "wake-up\n",
			    stderr);
	});
	dispatch_release(queue);
	if (!outputless())
		return 1;
	if (status || !total)
		return status ? status : 1;
	puts("PASS: fullscreen reveal wake-ups reach a separate "
	    "non-tile process");
	return 0;
}
