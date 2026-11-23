/* Media applet state via MediaRemote; at most one read in flight. */
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <stddef.h>

#include "tray-playing.h"

#define MEDIAREMOTE "/System/Library/PrivateFrameworks/MediaRemote.framework/MediaRemote"

typedef void (*GetPlaying)(dispatch_queue_t queue, void (^reply)(Boolean));
typedef void (*Register)(dispatch_queue_t queue);

static GetPlaying getplaying;
static CFStringRef changename;
static int loaded, watching, reading, again;
static TrayPlayingChanged changed;
static void *changedcontext;
static const char *shown;

const char *
tray_playing_icon(int playing)
{
	return playing ? "media-playback-playing" : "media-playback-paused";
}

static int
load(void)
{
	void *fw;
	Register reg;
	CFStringRef *name;

	if (loaded) return getplaying != NULL;
	loaded = 1;
	if (!(fw = dlopen(MEDIAREMOTE, RTLD_NOW))) return 0;
	getplaying = (GetPlaying)dlsym(fw, "MRMediaRemoteGetNowPlayingApplicationIsPlaying");
	reg = (Register)dlsym(fw, "MRMediaRemoteRegisterForNowPlayingNotifications");
	name = dlsym(fw, "kMRMediaRemoteNowPlayingApplicationIsPlayingDidChangeNotification");
	changename = name ? *name : NULL;
	if (reg) reg(dispatch_get_main_queue());
	return getplaying != NULL;
}

static void request(void);

static void
replied(int playing)
{
	const char *icon;
	reading = 0;
	if (!watching) return;
	if (again) { again = 0; request(); return; }
	if ((icon = tray_playing_icon(playing)) == shown) return;
	shown = icon;
	changed(icon, changedcontext);
}

static void
request(void)
{
	if (reading) { again = 1; return; }
	reading = 1;
	getplaying(dispatch_get_main_queue(), ^(Boolean playing) { replied(playing); });
}

static void
notified(CFNotificationCenterRef center, void *observer, CFNotificationName name,
    const void *object, CFDictionaryRef info)
{
	(void)center; (void)observer; (void)name; (void)object; (void)info;
	if (watching) request();
}

void
tray_playing_start(TrayPlayingChanged callback, void *context)
{
	tray_playing_stop();
	changed = callback;
	changedcontext = context;
	shown = NULL;
	watching = 1;
	if (!load()) {
		shown = tray_playing_icon(1);
		changed(shown, changedcontext);
		return;
	}
	if (changename)
		CFNotificationCenterAddObserver(CFNotificationCenterGetLocalCenter(), &watching,
		    notified, changename, NULL, CFNotificationSuspensionBehaviorDeliverImmediately);
	request();
}

void
tray_playing_stop(void)
{
	if (!watching) return;
	watching = again = 0;
	if (changename)
		CFNotificationCenterRemoveObserver(CFNotificationCenterGetLocalCenter(),
		    &watching, changename, NULL);
}
