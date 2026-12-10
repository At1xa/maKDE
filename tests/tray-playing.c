#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>

#include "../src/panel/tray-applets.h"

#define CHECK(e)                                                              \
        do {                                                                  \
                if (!(e)) {                                                   \
                        printf("%s:%d: failed %s\n", __FILE__, __LINE__, #e); \
                        return 1;                                             \
                }                                                             \
        } while (0)

static void changed(const char *icon, const char *label, void *context);

static int reports, repeats;
static const char *last;

/* Media may really start or stop meanwhile; each report is a change. */
static void
changed(const char *icon, const char *label, void *context)
{
	(void)label;
	(void)context;
	if (last && !strcmp(last, icon))
		repeats++;
	reports++;
	last = icon;
}

int
main(void)
{
	int i, seen;

	CHECK(!strcmp(tray_playing_icon(1), "media-playback-playing"));
	CHECK(!strcmp(tray_playing_icon(0), "media-playback-paused"));
	/* Starting reports the current icon, on the main queue. */
	tray_playing_start(changed, NULL);
	for (i = 0; i < 40 && !reports; i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, 1);
	CHECK(reports >= 1 && !strncmp(last, "media-playback-", 15));
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.2, 0);
	CHECK(!repeats);
	/* A reply arriving after stop reports nothing. */
	tray_playing_start(changed, NULL);
	tray_playing_stop();
	seen = reports;
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.5, 0);
	CHECK(reports == seen);
	tray_playing_stop();
	printf("PASS: now playing %s: reports only changes, nothing after "
	    "stop\n", last);
	return 0;
}
