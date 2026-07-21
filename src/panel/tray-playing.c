/*
 * The media applet's state: whether the now-playing application plays.
 * MediaRemote posts its change notification through the local notification
 * center; each read is a request to mediaremoted, so at most one is in
 * flight and a burst of notifications costs one more read. Registration is
 * never undone: in Control Center it would switch off Control Center's own.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <stddef.h>

#include "tray-playing.h"

#define MEDIAREMOTE \
    "/System/Library/PrivateFrameworks/MediaRemote.framework/MediaRemote"

typedef void (*GetPlaying)(dispatch_queue_t queue, void (^reply)(Boolean));
typedef void (*Register)(dispatch_queue_t queue);

static int load(void);
static void request(void);
static void replied(int playing);
static void notified(CFNotificationCenterRef center, void *observer,
    CFNotificationName name, const void *object, CFDictionaryRef info);

static GetPlaying getplaying;
static CFStringRef changename;
static int loaded, registered;
/* Used on the main queue only. */
static TrayPlayingChanged changed;
static void *changedcontext;
static int watching, reading, again;
static const char *shown;

const char *
tray_playing_icon(int playing)
{
	return playing ? "media-playback-playing" : "media-playback-paused";
}

static int
load(void)
{
	void *framework;
	Register reg;
	CFStringRef *name;

	if (loaded)
		return getplaying != NULL;
	loaded = 1;
	if (!(framework = dlopen(MEDIAREMOTE, RTLD_NOW)))
		return 0;
	getplaying = (GetPlaying)dlsym(framework,
	    "MRMediaRemoteGetNowPlayingApplicationIsPlaying");
	reg = (Register)dlsym(framework,
	    "MRMediaRemoteRegisterForNowPlayingNotifications");
	name = dlsym(framework,
	    "kMRMediaRemoteNowPlayingApplicationIsPlaying"
	    "DidChangeNotification");
	changename = name ? *name : NULL;
	if (reg && !registered) {
		reg(dispatch_get_main_queue());
		registered = 1;
	}
	return getplaying != NULL;
}

static void
request(void)
{
	if (reading) {
		again = 1;
		return;
	}
	reading = 1;
	getplaying(dispatch_get_main_queue(), ^(Boolean playing) {
		replied(playing);
	});
}

static void
replied(int playing)
{
	const char *icon;

	reading = 0;
	if (!watching)
		return;
	if (again) {
		again = 0;
		request();
		return;
	}
	icon = tray_playing_icon(playing);
	if (icon == shown)
		return;
	shown = icon;
	changed(icon, changedcontext);
}

static void
notified(CFNotificationCenterRef center, void *observer,
    CFNotificationName name, const void *object, CFDictionaryRef info)
{
	(void)center;
	(void)observer;
	(void)name;
	(void)object;
	(void)info;
	if (watching)
		request();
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
		CFNotificationCenterAddObserver(
		    CFNotificationCenterGetLocalCenter(), &watching, notified,
		    changename, NULL,
		    CFNotificationSuspensionBehaviorDeliverImmediately);
	request();
}

void
tray_playing_stop(void)
{
	if (!watching)
		return;
	watching = 0;
	again = 0;
	if (changename)
		CFNotificationCenterRemoveObserver(
		    CFNotificationCenterGetLocalCenter(), &watching,
		    changename, NULL);
}
