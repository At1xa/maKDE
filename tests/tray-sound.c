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

static int reports;
static const char *last;

static void
changed(const char *icon, const char *label, void *context)
{
	(void)label;
	(void)context;
	reports++;
	last = icon;
}

int
main(void)
{
	int i;

	/* plasma-pa's thresholds. */
	CHECK(!strcmp(tray_sound_icon(1, 1), "audio-volume-muted"));
	CHECK(!strcmp(tray_sound_icon(0, 0.004), "audio-volume-muted"));
	CHECK(!strcmp(tray_sound_icon(0, 0.25), "audio-volume-low"));
	CHECK(!strcmp(tray_sound_icon(0, 0.26), "audio-volume-medium"));
	CHECK(!strcmp(tray_sound_icon(0, 0.75), "audio-volume-medium"));
	CHECK(!strcmp(tray_sound_icon(0, 0.76), "audio-volume-high"));
	/* Starting reports the current icon once, on the main queue. */
	tray_sound_start(changed, NULL);
	CHECK(reports == 0);
	for (i = 0; i < 40 && !reports; i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, 1);
	CHECK(reports == 1 && !strncmp(last, "audio-volume-", 13));
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.2, 0);
	CHECK(reports == 1);
	/* A restart reports again; nothing after stopping. */
	tray_sound_start(changed, NULL);
	tray_sound_stop();
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.2, 0);
	CHECK(reports == 1);
	tray_sound_stop();
	printf("PASS: sound %s: thresholds, one report per change, stop\n",
	    last);
	return 0;
}
