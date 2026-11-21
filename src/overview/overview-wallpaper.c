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
        (mkd_kind(v, "NSValue") && \
         MSG(void *, v, "pointerValue") == (void *)retire)
#define OV_OWNER_KEY MKD_SEL("mkdOverviewWallpaperOwner")
static int ret = 1, ul;
static void retire(void);
static int
ready(void)
{
	return ret && !mkd_menubar_fade_attached() &&
	       !mkd_tiling_reserve_active() &&
	       !OURS(mkd_assoc(CLS("CAContext"), OV_OWNER_KEY));
}
static void
retire(void)
{
	ret = 1;
	mkd_menubar_fade_set_observer(0);
	mkd_menubar_fade_restore();
	mkd_tiling_reserve_restore();
	if (OURS(mkd_assoc(CLS("CAContext"), OV_OWNER_KEY)))
		mkd_setassoc(CLS("CAContext"), OV_OWNER_KEY, nil);
	mkd_unload_later(retire, 0, mkd_calls(), ready, &ul);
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
	id v = mkd_assoc(CLS("CAContext"), OV_OWNER_KEY);
	int o = OURS(v);
	if (c && ul && !mkd_unload_rearm(&ul))
		c[2] = "ERROR: Overview runtime unloading.\n";
	else if (!c || !strcmp(c[0], "activate")) {
		if (ret || !o) {
			if (c || !ul) {
				Dl_info di;
				void (*rel)(void) =
					mkd_kind(v, "NSValue") ?
						MSG(void *, v,
						    "pointerValue") :
						0;
				if (rel && rel != retire &&
				    dladdr((void *)rel, &di) && di.dli_fname)
					rel();
				ret = 0;
				mkd_setassoc(CLS("CAContext"), OV_OWNER_KEY,
				             MSG1(id, CLS("NSValue"),
				                  "valueWithPointer:", void *,
				                  retire));
				mkd_menubar_fade_install();
			}
		} else if (!mkd_menubar_fade_active())
			mkd_menubar_fade_install();
		if (!c) {
			dispatch_group_leave(mkd_calls());
			return objc_autoreleasePoolPop(pool);
		}
		c[2] = !ret && OURS(mkd_assoc(CLS("CAContext"),
		                              OV_OWNER_KEY)) ?
		               ms[3] :
		               "ERROR: Overview fade activation failed.\n";
	} else if (!strcmp(c[0], "status"))
		c[2] = ms[(!ret << 1) | o];
	else if (!strcmp(c[0], "tiling-status")) {
		static char st[4][256];
		static unsigned sn;
		unsigned slot =
			__atomic_fetch_add(&sn, 1, __ATOMIC_RELAXED) & 3u;
		char body[224];
		mkd_tiling_reserve_status(body, sizeof(body));
		snprintf(st[slot], sizeof(st[slot]), "%s: %s\n",
		         mkd_tiling_reserve_active() ? "PASS" : "HALT", body);
		c[2] = st[slot];
	} else if (!strcmp(c[0], "restore")) {
		retire();
		c[2] = "PASS: Overview fade restored.\n";
	} else if (!strcmp(c[0], "tiling")) {
		uint32_t top = 0, bot = 0;
		int nd = 0;
		c[2] = !mkd_tiling_reserve_parse(c[1], &top, &bot, &nd) ?
		               "ERROR: invalid tiling reserve arguments.\n" :
		       !mkd_tiling_reserve_apply(top, bot, nd) ?
		               "ERROR: tiling reserve activation failed.\n" :
		               "PASS: Overview tiling reserve updated.\n";
	} else
		c[2] = "ERROR: unknown overview command.\n";
	objc_autoreleasePoolPop(pool);
}
__attribute__((visibility("default"))) const char *
mkd_overview_call(const char *cmd, const char *arg)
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
	dispatch_group_enter(mkd_calls());
	dispatch_async_f(dispatch_get_main_queue(), 0, ov_ans);
}
