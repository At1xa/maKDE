/* The sound applet's state: default output volume and mute on a private serial queue. */
#include <CoreAudio/CoreAudio.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <stddef.h>

#include "tray-sound.h"

static void readlevel(int readvolume, int readmute);
static void bind(int on);
static void report(void *icon);

static const AudioObjectPropertyAddress defaultoutput = {
	kAudioHardwarePropertyDefaultOutputDevice,
	kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain
};
static const AudioObjectPropertyAddress muteaddress = {
	kAudioDevicePropertyMute, kAudioDevicePropertyScopeOutput,
	kAudioObjectPropertyElementMain
};
static const AudioObjectPropertyAddress volumeaddresses[] = {
	{ kAudioDevicePropertyVolumeScalar, kAudioDevicePropertyScopeOutput,
	    kAudioObjectPropertyElementMain },
	{ 'vmvc', kAudioDevicePropertyScopeOutput, kAudioObjectPropertyElementMain },
	{ kAudioDevicePropertyVolumeScalar, kAudioDevicePropertyScopeOutput, 1 }
};

static AudioObjectID device = kAudioObjectUnknown;
static AudioObjectPropertyAddress volumeaddress;
static int hasvolume, hasmute, watching;
static Float32 volume = 1;
static UInt32 muted;
static const char *shown;
static dispatch_queue_t queue;
static AudioObjectPropertyListenerBlock levelchanged, outputchanged;
static TraySoundChanged changed;
static void *changedcontext;

const char *
tray_sound_icon(int muted_val, double vol)
{
	long percent;
	if (muted_val || !isfinite(vol) || vol <= 0) return "audio-volume-muted";
	percent = lround(vol * 100);
	if (percent <= 0) return "audio-volume-muted";
	if (percent <= 25) return "audio-volume-low";
	if (percent <= 75) return "audio-volume-medium";
	return "audio-volume-high";
}

static void
readlevel(int readvolume, int readmute)
{
	UInt32 size;
	const char *icon;

	if (readvolume && hasvolume) {
		size = sizeof(volume);
		AudioObjectGetPropertyData(device, &volumeaddress, 0, NULL, &size, &volume);
	}
	if (readmute && hasmute) {
		size = sizeof(muted);
		AudioObjectGetPropertyData(device, &muteaddress, 0, NULL, &size, &muted);
	}
	if ((icon = tray_sound_icon(muted != 0, volume)) == shown)
		return;
	shown = icon;
	dispatch_async_f(dispatch_get_main_queue(), (void *)icon, report);
}

static void
bind(int on)
{
	UInt32 size;
	size_t i;

	if (device != kAudioObjectUnknown) {
		if (hasvolume)
			AudioObjectRemovePropertyListenerBlock(device, &volumeaddress, queue, levelchanged);
		if (hasmute)
			AudioObjectRemovePropertyListenerBlock(device, &muteaddress, queue, levelchanged);
		device = kAudioObjectUnknown;
		hasvolume = hasmute = 0;
	}
	volume = 1; muted = 0; shown = NULL;
	if (!on) return;
	size = sizeof(device);
	if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &defaultoutput, 0, NULL,
	    &size, &device) || !device) {
		device = kAudioObjectUnknown;
		return;
	}
	for (i = 0; i < sizeof(volumeaddresses) / sizeof(volumeaddresses[0]); i++)
		if (AudioObjectHasProperty(device, &volumeaddresses[i])) {
			volumeaddress = volumeaddresses[i];
			hasvolume = 1;
			break;
		}
	hasmute = AudioObjectHasProperty(device, &muteaddress);
	if (hasvolume)
		AudioObjectAddPropertyListenerBlock(device, &volumeaddress, queue, levelchanged);
	if (hasmute)
		AudioObjectAddPropertyListenerBlock(device, &muteaddress, queue, levelchanged);
}

static void report(void *icon) { if (watching) changed(icon, changedcontext); }

void
tray_sound_start(TraySoundChanged callback, void *context)
{
	tray_sound_stop();
	if (!queue) {
		queue = dispatch_queue_create("org.mak4.tray-sound", DISPATCH_QUEUE_SERIAL);
		levelchanged = ^(UInt32 count, const AudioObjectPropertyAddress *what) {
			int mute = 0, other = 0;
			for (UInt32 i = 0; i < count; i++) {
				if (what[i].mSelector == kAudioDevicePropertyMute) mute = 1;
				else other = 1;
			}
			readlevel(other, mute);
		};
		outputchanged = ^(UInt32 count, const AudioObjectPropertyAddress *what) {
			(void)count; (void)what;
			bind(1); readlevel(1, 1);
		};
	}
	changed = callback;
	changedcontext = context;
	watching = 1;
	dispatch_sync(queue, ^{
		AudioObjectAddPropertyListenerBlock(kAudioObjectSystemObject, &defaultoutput,
		    queue, outputchanged);
		bind(1); readlevel(1, 1);
	});
}

void
tray_sound_stop(void)
{
	if (!watching) return;
	watching = 0;
	dispatch_sync(queue, ^{
		AudioObjectRemovePropertyListenerBlock(kAudioObjectSystemObject, &defaultoutput,
		    queue, outputchanged);
		bind(0);
	});
}
