#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../dock/menubar-fade.h"
#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc.h"
#include "tiling-reserve.h"
#define OURS(v)                     \
        (mak4_kind(v, "NSValue") && \
         MSG(void *, v, "pointerValue") == (void *)retire)
static int ret = 1, ul;
static void retire(void);
static int
ready(void)
{
	return ret && !mak4_menubar_fade_active() &&
	       !mak4_tiling_reserve_active() &&
	       !OURS(mak4_assoc(
		       CLS("CAContext"),
		       sel_registerName("mak4OverviewWallpaperOwner")));
}
static void
retire(void)
{
	ret = 1;
	mak4_menubar_fade_set_observer(0);
	mak4_menubar_fade_restore();
	mak4_tiling_reserve_restore();
	if (OURS(mak4_assoc(CLS("CAContext"),
	                    sel_registerName("mak4OverviewWallpaperOwner"))))
		mak4_setassoc(CLS("CAContext"),
		              sel_registerName("mak4OverviewWallpaperOwner"),
		              nil);
	mak4_unload_later(retire, 0, mak4_calls(), ready, &ul);
}
static void
ov_ans(void *ctx)
{
	static const char *const ms[4] = {
		"HALT: Overview fade inactive.\n",
		"ERROR: Overview retired active.\n",
		"ERROR: Overview owner mismatch.\n",
		"PASS: Overview fade active.\n",
	};
	const char **c = ctx;
	void *pool = objc_autoreleasePoolPush();
	id v = mak4_assoc(CLS("CAContext"),
	                  sel_registerName("mak4OverviewWallpaperOwner"));
	int o = OURS(v);
	if (c && ul && !mak4_unload_rearm(&ul))
		c[2] = "ERROR: Overview runtime unloading.\n";
	else if (!c || !strcmp(c[0], "activate")) {
		if (ret || !o) {
			if (c || !ul) {
				void (*rel)(void) =
					mak4_kind(v, "NSValue") ?
						MSG(void *, v,
						    "pointerValue") :
						0;
				if (rel && rel != retire)
					rel();
				ret = 0;
				mak4_setassoc(
					CLS("CAContext"),
					sel_registerName(
						"mak4OverviewWallpaperOwner"),
					MSG1(id, CLS("NSValue"),
					     "valueWithPointer:", void *,
					     retire));
				mak4_menubar_fade_install();
			}
		} else if (!mak4_menubar_fade_active())
			mak4_menubar_fade_install();
		if (!c) {
			dispatch_group_leave(mak4_calls());
			return objc_autoreleasePoolPop(pool);
		}
		c[2] = !ret && OURS(mak4_assoc(
				       CLS("CAContext"),
				       sel_registerName("mak4OverviewWallpaper"
				                        "Owner"))) ?
		               ms[3] :
		               "ERROR: Overview fade activation failed.\n";
	} else if (!strcmp(c[0], "status"))
		c[2] = ms[(!ret << 1) | o];
	else if (!strcmp(c[0], "tiling-status")) {
		static char st[256];
		char body[224];
		mak4_tiling_reserve_status(body, sizeof(body));
		snprintf(st, sizeof(st), "%s: %s\n",
		         mak4_tiling_reserve_active() ? "PASS" : "HALT", body);
		c[2] = st;
	} else if (!strcmp(c[0], "restore")) {
		retire();
		c[2] = "PASS: Overview fade restored.\n";
	} else if (!strcmp(c[0], "tiling")) {
		uint32_t top = 0, bot = 0;
		int nd = 0;
		c[2] = !mak4_tiling_reserve_parse(c[1], &top, &bot, &nd) ?
		               "ERROR: invalid tiling reserve arguments.\n" :
		       !mak4_tiling_reserve_apply(top, bot, nd) ?
		               "ERROR: tiling reserve activation failed.\n" :
		               "PASS: Overview tiling reserve updated.\n";
	} else
		c[2] = "ERROR: unknown overview command.\n";
	objc_autoreleasePoolPop(pool);
}
__attribute__((visibility("default"))) const char *
mak4_overview_call(const char *cmd, const char *arg)
{
	const char *c[3] = { cmd, arg, "ERROR: overview runtime no reply.\n" };
	if (!cmd || !*cmd)
		return "ERROR: missing overview command.\n";
	pthread_main_np() ?
		ov_ans(c) :
		dispatch_sync_f(dispatch_get_main_queue(), c, ov_ans);
	return c[2];
}
__attribute__((constructor)) static void
start(void)
{
	dispatch_group_enter(mak4_calls());
	dispatch_async_f(dispatch_get_main_queue(), 0, ov_ans);
}
