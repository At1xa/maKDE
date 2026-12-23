/* Audio volume and media playback state monitors for the System Tray. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "../util.h"
#include "tray-applets.h"

typedef struct {
	uint32_t s, sc, el;
} AAddr;

typedef void (^ABlk)(uint32_t, const AAddr *);

enum {
	AUDIO_SYSTEM_OBJECT = 1
};

extern Boolean AudioObjectHasProperty(uint32_t, const AAddr *);
extern int32_t AudioObjectGetPropertyData(uint32_t, const AAddr *, uint32_t,
                                          const void *, uint32_t *, void *);
extern int32_t AudioObjectSetPropertyData(uint32_t, const AAddr *, uint32_t,
                                          const void *, uint32_t,
                                          const void *);
extern int32_t AudioObjectAddPropertyListenerBlock(uint32_t, const AAddr *,
                                                   dispatch_queue_t, ABlk);
extern int32_t AudioObjectRemovePropertyListenerBlock(uint32_t, const AAddr *,
                                                      dispatch_queue_t, ABlk);

static int mr_load, mr_on, mr_busy, mr_again, mr_registered;
static int snd_hasv, snd_hasm, snd_on, snd_hinted;
static uint64_t snd_gen;
static TrayStateChanged mr_cb, snd_cb;
static void *mr_ctx, *snd_ctx;
static void (*mr_get)(dispatch_queue_t, void (^)(Boolean));
static void (*mr_reg)(dispatch_queue_t);
static void (*mr_unreg)(void);
static CFStringRef mr_nm;
static const char *mr_shown, *snd_shown;
static const AAddr snd_out = { 'dOut', 'glob', 0 };
static const AAddr snd_mute = { 'mute', 'outp', 0 };
static const AAddr snd_vols[3] = { { 'volm', 'outp', 0 },
                                   { 'vmvc', 'outp', 0 },
                                   { 'volm', 'outp', 1 } };
static uint32_t snd_dev, snd_m;
static AAddr snd_vol;
static float snd_v = 1;
static dispatch_queue_t snd_q;
static ABlk snd_lcb, snd_ocb;

static inline int32_t
audio_get_prop(uint32_t dev, const AAddr *addr, void *out, uint32_t sz)
{
	return AudioObjectGetPropertyData(dev, addr, 0, NULL, &sz, out);
}

static inline void
audio_set_listener(int on, uint32_t dev, const AAddr *addr, ABlk blk)
{
	if (on)
		AudioObjectAddPropertyListenerBlock(dev, addr, snd_q, blk);
	else
		AudioObjectRemovePropertyListenerBlock(dev, addr, snd_q, blk);
}

const char *
tray_playing_icon(int p)
{
	return p ? "media-playback-playing" : "media-playback-paused";
}

static void
mr_req(void)
{
	if (mr_busy) {
		mr_again = 1;
		return;
	}
	mr_busy = 1;
	mr_get(dispatch_get_main_queue(), ^(Boolean p) {
	  const char *ic;

	  mr_busy = 0;
	  if (!mr_on)
		  return;
	  if (mr_again) {
		  mr_again = 0;
		  mr_req();
	  } else if ((ic = tray_playing_icon(p)) != mr_shown) {
		  mr_shown = ic;
		  if (mr_cb)
			  mr_cb(ic, "", mr_ctx);
	  }
	});
}

static void
mr_note(CFNotificationCenterRef c, void *o, CFNotificationName n,
        const void *obj, CFDictionaryRef info)
{
	(void)c;
	(void)o;
	(void)n;
	(void)obj;
	(void)info;
	if (mr_on)
		mr_req();
}

void
tray_playing_start(TrayStateChanged cb, void *ctx)
{
	void *fw;
	CFStringRef *nm;

	tray_playing_stop();
	mr_cb = cb;
	mr_ctx = ctx;
	mr_shown = NULL;
	mr_on = 1;
	if (!mr_load) {
		mr_load = 1;
		fw = dlopen("/System/Library/PrivateFrameworks/"
		            "MediaRemote.framework/MediaRemote",
		            RTLD_NOW);
		if (fw) {
			mr_get = dlsym(fw, "MRMediaRemoteGetNowPlayingApplicat"
			                   "ionIsPlaying");
			mr_reg = dlsym(fw, "MRMediaRemoteRegisterForNowPlaying"
			                   "Notifications");
			mr_unreg = dlsym(fw, "MRMediaRemoteUnregisterForNowPla"
			                     "yingNotifications");
			nm = dlsym(fw, "kMRMediaRemoteNowPlayingApplicationIsP"
			               "layingDidChangeNotification");
			mr_nm = nm ? *nm : NULL;
		}
	}
	if (mr_reg && !mr_registered) {
		mr_reg(dispatch_get_main_queue());
		mr_registered = 1;
	}
	if (!mr_get) {
		mr_shown = tray_playing_icon(1);
		if (mr_cb)
			mr_cb(mr_shown, "", mr_ctx);
	} else {
		CFNotificationSuspensionBehavior sb =
			CFNotificationSuspensionBehaviorDeliverImmediately;
		if (mr_nm)
			CFNotificationCenterAddObserver(
				CFNotificationCenterGetLocalCenter(), &mr_on,
				mr_note, mr_nm, NULL, sb);
		mr_req();
	}
}

void
tray_playing_stop(void)
{
	if (!mr_on)
		return;
	mr_on = 0;
	mr_again = 0;
	if (mr_nm)
		CFNotificationCenterRemoveObserver(
			CFNotificationCenterGetLocalCenter(), &mr_on, mr_nm,
			NULL);
	if (mr_registered && mr_unreg) {
		mr_unreg();
		mr_registered = 0;
	}
	mr_cb = NULL;
	mr_ctx = NULL;
}

const char *
tray_sound_icon(int m, double v)
{
	long p = !m && isfinite(v) && v > 0 ? lround(v * 100) : 0;

	if (p <= 0)
		return "audio-volume-muted";
	if (p <= 25)
		return "audio-volume-low";
	if (p <= 75)
		return "audio-volume-medium";
	return "audio-volume-high";
}

static void
snd_read(int rv, int rm)
{
	const char *ic;
	uint64_t gen = __atomic_load_n(&snd_gen, __ATOMIC_ACQUIRE);

	if (!__atomic_load_n(&snd_on, __ATOMIC_ACQUIRE))
		return;
	if (rv && snd_hasv)
		audio_get_prop(snd_dev, &snd_vol, &snd_v, sizeof(snd_v));
	if (rm && snd_hasm)
		audio_get_prop(snd_dev, &snd_mute, &snd_m, sizeof(snd_m));
	ic = tray_sound_icon(snd_m != 0, snd_v);
	if (ic != snd_shown) {
		snd_shown = ic;
		dispatch_async(dispatch_get_main_queue(), ^{
		  if (__atomic_load_n(&snd_on, __ATOMIC_ACQUIRE) &&
		      __atomic_load_n(&snd_gen, __ATOMIC_ACQUIRE) == gen &&
		      snd_cb)
			  snd_cb(ic, "", snd_ctx);
		});
	}
}

static void
snd_set_power_hints(void)
{
	static const AAddr hints[3] = {
		{ 'powh', 'glob', 0 },
		{ 'slep', 'glob', 0 },
		{ 'unld', 'glob', 0 },
	};
	uint32_t val = 1;
	size_t i;

	if (snd_hinted)
		return;
	snd_hinted = 1;
	for (i = 0; i < LEN(hints); i++)
		AudioObjectSetPropertyData(AUDIO_SYSTEM_OBJECT, &hints[i], 0,
		                           NULL, sizeof(val), &val);
}

static void
snd_bind(int on)
{
	size_t i;

	if (snd_dev) {
		if (snd_hasv)
			audio_set_listener(0, snd_dev, &snd_vol, snd_lcb);
		if (snd_hasm)
			audio_set_listener(0, snd_dev, &snd_mute, snd_lcb);
		snd_dev = 0;
		snd_hasv = 0;
		snd_hasm = 0;
	}
	snd_v = 1;
	snd_m = 0;
	snd_shown = NULL;
	if (!on ||
	    audio_get_prop(AUDIO_SYSTEM_OBJECT, &snd_out, &snd_dev,
	                   sizeof(snd_dev)) ||
	    !snd_dev) {
		snd_dev = 0;
		return;
	}
	for (i = 0; i < LEN(snd_vols) && !snd_hasv; i++) {
		if (AudioObjectHasProperty(snd_dev, &snd_vols[i])) {
			snd_vol = snd_vols[i];
			snd_hasv = 1;
		}
	}
	snd_hasm = AudioObjectHasProperty(snd_dev, &snd_mute);
	if (snd_hasv)
		audio_set_listener(1, snd_dev, &snd_vol, snd_lcb);
	if (snd_hasm)
		audio_set_listener(1, snd_dev, &snd_mute, snd_lcb);
}

void
tray_sound_start(TrayStateChanged cb, void *ctx)
{
	uint64_t gen;

	tray_sound_stop();
	if (!snd_q) {
		snd_q = dispatch_queue_create("org.makde.tray-sound", 0);
		snd_lcb = ^(uint32_t n, const AAddr *w) {
		  int m = 0, o = 0;
		  uint32_t i;

		  for (i = 0; i < n; i++) {
			  if (w[i].s == 'mute')
				  m = 1;
			  else
				  o = 1;
		  }
		  snd_read(o, m);
		};
		snd_ocb = ^(uint32_t n, const AAddr *w) {
		  (void)n;
		  (void)w;
		  snd_bind(1);
		  snd_read(1, 1);
		};
	}
	snd_cb = cb;
	snd_ctx = ctx;
	gen = __atomic_add_fetch(&snd_gen, 1, __ATOMIC_ACQ_REL);
	__atomic_store_n(&snd_on, 1, __ATOMIC_RELEASE);
	dispatch_async(snd_q, ^{
	  if (!__atomic_load_n(&snd_on, __ATOMIC_ACQUIRE) ||
	      __atomic_load_n(&snd_gen, __ATOMIC_ACQUIRE) != gen)
		  return;
	  snd_set_power_hints();
	  audio_set_listener(1, AUDIO_SYSTEM_OBJECT, &snd_out, snd_ocb);
	  snd_bind(1);
	  snd_read(1, 1);
	});
}

void
tray_sound_stop(void)
{
	if (!__atomic_load_n(&snd_on, __ATOMIC_ACQUIRE))
		return;
	__atomic_store_n(&snd_on, 0, __ATOMIC_RELEASE);
	__atomic_add_fetch(&snd_gen, 1, __ATOMIC_ACQ_REL);
	dispatch_sync(snd_q, ^{
	  audio_set_listener(0, AUDIO_SYSTEM_OBJECT, &snd_out, snd_ocb);
	  snd_bind(0);
	});
	snd_cb = NULL;
	snd_ctx = NULL;
}
