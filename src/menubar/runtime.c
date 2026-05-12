/* WindowServer runtime entry point and command dispatcher. */
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kawase.h"
#include "server-channel.h"
#include "server-outputs.h"
#include "server-skylight.h"
#include "window-drag.h"

extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);

static int
retired(void)
{
	if (mak4_kawase_hooked() || mak4_window_drag_installed())
		return 0;
	mak4_kawase_destroy();
	return 1;
}

static int
fail(FILE *out, const char *error)
{
	fprintf(out, "ERROR: %s\n", error);
	return 1;
}

static int
execute(const char *cmd, FILE *out)
{
	const char *error = NULL;
	int gated, r, g, b, bar, strength, saturation, noise, mode;
	float background[3];
	struct Mak4KawaseSettings settings = {15, 150, 5};
	char verb[32];

	if (mak4_server_channel_closed())
		return fail(out, "WindowServer runtime is retiring");
	if (!strcmp(cmd, "retire")) {
		gated = mak4_server_outputs_gated(&error);
		if (gated < 0)
			return fail(out, error);
		if (gated && (error = mak4_server_outputs_restore(out)))
			return fail(out, error);
		mak4_server_patch_clear();
		mak4_window_drag_remove(mak4_server_patch);
		if ((error = mak4_server_patch_error()))
			return fail(out, error);
		error = mak4_kawase_remove(mak4_server_patch, out);
		if (!error)
			error = mak4_server_patch_error();
		if (error)
			return fail(out, error);
		if (!mak4_server_channel_retire(retired))
			return fail(out, "Cannot schedule WindowServer "
			    "runtime retirement");
		fputs("PASS: WindowServer runtime retiring after outstanding "
		    "calls.\n", out);
		return 0;
	}
	if (!strncmp(cmd, "outputs-retire ", 15)) {
		if (sscanf(cmd + 15, "%d %d %d %d", &r, &g, &b, &bar) != 4 ||
		    r < 0 || r >= 256 || g < 0 || g >= 256 ||
		    b < 0 || b >= 256 || bar < 0 || bar > 256)
			return fail(out, "outputs-retire takes the panel "
			    "background as R G B, 0-255, and its top strip, "
			    "0-256 pt");
		mak4_server_patch_clear();
		error = mak4_window_drag_install(mak4_skylight_slide(), bar,
		    mak4_server_patch);
		if (!error)
			error = mak4_server_patch_error();
		if (error)
			return fail(out, error);
		background[0] = r / 255.0f;
		background[1] = g / 255.0f;
		background[2] = b / 255.0f;
		if ((error = mak4_server_outputs_retire(background, bar,
		    out))) {
			mak4_server_patch_clear();
			mak4_window_drag_remove(mak4_server_patch);
			return fail(out, error);
		}
		return 0;
	}
	if (!strcmp(cmd, "outputs-restore")) {
		if ((error = mak4_server_outputs_restore(out)))
			return fail(out, error);
		mak4_server_patch_clear();
		mak4_window_drag_remove(mak4_server_patch);
		if ((error = mak4_server_patch_error()))
			return fail(out, error);
		return 0;
	}
	if (!strcmp(cmd, "outputs-status")) {
		if ((error = mak4_server_outputs_report(out)))
			return fail(out, error);
		fprintf(out, "Window drag exclusion %s, %lu rectangle(s).\n",
		    mak4_window_drag_installed() ? "installed" : "native",
		    mak4_window_drag_calls());
		return 0;
	}
	if (!strcmp(cmd, "outputs-trace")) {
		if ((error = mak4_server_outputs_trace(out)))
			return fail(out, error);
		return 0;
	}
	if (!strcmp(cmd, "track-status")) {
		if ((error = mak4_server_tracking_report(out)))
			return fail(out, error);
		return 0;
	}
	if (!strncmp(cmd, "kawase-on", 9) ||
	    !strncmp(cmd, "kawase-passive", 14)) {
		if (sscanf(cmd, "%31s", verb) != 1 ||
		    (strcmp(verb, "kawase-on") &&
		    strcmp(verb, "kawase-passive"))) {
			fprintf(out, "ERROR: Unknown command: %s\n", cmd);
			return 1;
		}
		if (sscanf(cmd + strlen(verb), "%d %d %d", &strength,
		    &saturation, &noise) == 3) {
			settings.strength = strength;
			settings.saturation = saturation;
			settings.noise = noise;
		}
		mode = !strcmp(verb, "kawase-on") ?
		    MAK4_KAWASE_ACTIVE : MAK4_KAWASE_PASSIVE;
		mak4_server_patch_clear();
		error = mak4_kawase_install(mak4_server_patch, mode,
		    &settings, out);
		if (!error)
			error = mak4_server_patch_error();
		if (error)
			return fail(out, error);
		return 0;
	}
	if (!strcmp(cmd, "kawase-off")) {
		mak4_server_patch_clear();
		error = mak4_kawase_remove(mak4_server_patch, out);
		if (!error)
			error = mak4_server_patch_error();
		if (error)
			return fail(out, error);
		return 0;
	}
	if (!strcmp(cmd, "kawase-status")) {
		mak4_kawase_report(out);
		return 0;
	}
	if (!strcmp(cmd, "kawase-trace")) {
		mak4_kawase_trace(out);
		return 0;
	}
	fprintf(out, "ERROR: Unknown command: %s\n", cmd);
	return 1;
}

int
menubar_run(const char *command, const char *path, const char *report)
{
	char part[PATH_MAX];
	FILE *out;
	void *pool;
	int rc = 1;

	(void)path;
	if (snprintf(part, sizeof(part), "%s.part", report) >=
	    (int)sizeof(part))
		return 1;
	if (!(out = fopen(part, "w")))
		return 1;
	pool = objc_autoreleasePoolPush();
	rc = execute(command, out);
	objc_autoreleasePoolPop(pool);
	fclose(out);
	rename(part, report);
	return rc;
}

__attribute__((constructor))
static void
listen_start(void)
{
	mak4_server_channel_listen(menubar_run);
}
