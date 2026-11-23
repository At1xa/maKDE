#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc.h"
#include "../dock/menubar-fade.h"

struct overview_call {
	const char *cmd;
	const char *arg;
	const char *reply;
};

static int retired = 1, unloading;

static void retire(void);

static const void *
registry_key(void)
{
	return sel_registerName("mak4OverviewWallpaperOwner");
}

static int
owner_is_ours(void)
{
	id current = objc_getAssociatedObject(CLS("CAContext"), registry_key());

	return current && mak4_kind(current, "NSValue") &&
	    MSG(void *, current, "pointerValue") == (void *)retire;
}

static int
ready(void)
{
	return retired && !mak4_menubar_fade_active() && !owner_is_ours();
}

static void
restore_state(void)
{
	retired = 1;
	mak4_menubar_fade_set_observer(NULL);
	mak4_menubar_fade_restore();
	if (owner_is_ours())
		objc_setAssociatedObject(CLS("CAContext"), registry_key(), nil,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

static void
retire(void)
{
	restore_state();
	mak4_unload_later(retire, NULL, mak4_calls(), ready, &unloading);
}

static void
activate(void)
{
	id previous;
	void (*release)(void);

	previous = objc_getAssociatedObject(CLS("CAContext"), registry_key());
	if (previous && mak4_kind(previous, "NSValue")) {
		/* A preceding runtime owns cleanup of its legacy wallpaper layers. */
		release = MSG(void *, previous, "pointerValue");
		if (release && release != retire)
			release();
	}
	retired = 0;
	objc_setAssociatedObject(CLS("CAContext"), registry_key(),
	    MSG1(id, CLS("NSValue"), "valueWithPointer:", void *, retire),
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	mak4_menubar_fade_install();
}

static void
start_on_main(void *context)
{
	(void)context;
	activate();
	dispatch_group_leave(mak4_calls());
}

static void
overview_answer(void *context)
{
	struct overview_call *c = (struct overview_call *)context;
	void *pool = objc_autoreleasePoolPush();
	int ours;

	if (unloading == 2 && !mak4_unload_rearm(&unloading)) {
		c->reply = "ERROR: Overview runtime unloading.\n";
		objc_autoreleasePoolPop(pool);
		return;
	}
	if (strcmp(c->cmd, "status") == 0) {
		ours = owner_is_ours();
		if (!retired && ours)
			c->reply = "PASS: Overview fade active.\n";
		else if (!retired)
			c->reply = "ERROR: Overview fade owner mismatch.\n";
		else if (ours)
			c->reply = "ERROR: Overview fade retired with active owner.\n";
		else
			c->reply = "HALT: Overview fade inactive.\n";
	} else if (strcmp(c->cmd, "restore") == 0) {
		if (!retired) {
			retire();
		} else {
			restore_state();
			if (!unloading)
				mak4_unload_later(retire, NULL, mak4_calls(),
				    ready, &unloading);
		}
		c->reply = "PASS: Overview fade restored.\n";
	} else if (strcmp(c->cmd, "activate") == 0) {
		if (retired || !owner_is_ours())
			activate();
		else if (!mak4_menubar_fade_active())
			mak4_menubar_fade_install();
		c->reply = (!retired && owner_is_ours()) ?
		    "PASS: Overview fade active.\n" :
		    "ERROR: Overview fade activation failed.\n";
	} else {
		c->reply = "ERROR: unknown overview command.\n";
	}
	objc_autoreleasePoolPop(pool);
}

__attribute__((visibility("default"))) const char *
mak4_overview_call(const char *cmd, const char *arg)
{
	struct overview_call c;

	if (!cmd || !*cmd)
		return "ERROR: missing overview command.\n";
	c.cmd = cmd;
	c.arg = arg ? arg : "";
	c.reply = "ERROR: overview runtime returned no reply.\n";
	if (pthread_main_np())
		overview_answer(&c);
	else
		dispatch_sync_f(dispatch_get_main_queue(), &c, overview_answer);
	return c.reply;
}

__attribute__((constructor)) static void
start(void)
{
	dispatch_group_enter(mak4_calls());
	dispatch_async_f(dispatch_get_main_queue(), NULL, start_on_main);
}
