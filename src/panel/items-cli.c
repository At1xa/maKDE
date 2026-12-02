#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

#include "../objc.h"
#include "../util.h"
#include "dock-recent.h"
#include "panel-host.h"
#include "server-settings.h"

extern id NSGenericException;
extern void NSSetUncaughtExceptionHandler(void (*handler)(id));

struct cli_context {
	int argc;
	char **argv;
	int rc;
};

static void
uncaught_handler(id exc)
{
	const char *ns = exc ? mkd_cstr(MID(exc, "name")) : NULL;
	const char *rs = exc ? mkd_cstr(MID(exc, "reason")) : NULL;
	fprintf(stderr, "Panel uncaught exception (%s): %s\n",
	        ns ? ns : "NSException", rs ? rs : "unknown");
}
static void
cli_err(struct cli_context *ctx, const char *msg)
{
	fputs(msg, stderr);
	ctx->rc = 2;
}
static void
run_cli(void *arg)
{
	struct cli_context *ctx = arg;
	int argc = ctx->argc, r;
	char **argv = ctx->argv;
	const char *cmd = argc >= 2 ? argv[1] : "";
	double duration = 0;

	if (argc == 2 && !strcmp(cmd, "status")) {
		ctx->rc = panelHostStatus(1, nil);
		return;
	}
	if (argc == 3 && !strcmp(cmd, "dock-plugin")) {
		ctx->rc = mkd_dock_plugin_helper_main(argv[2]);
		return;
	}
	if (argc == 3 && (r = mkd_panel_server_settings(cmd, argv[2])) >= 0) {
		ctx->rc = r;
		return;
	}
	if ((argc == 3 || argc == 4) && !strcmp(cmd, "panel")) {
		if (argc == 4 && !mkd_parse_double_range(
					 argv[3], 0.0, HUGE_VAL, 1, &duration))
			return cli_err(ctx, "Invalid duration\n");
		ctx->rc = runIntegratedPanel(STR(argv[2]), duration, 0);
		return;
	}
	cli_err(ctx, "usage: panel-items panel ROOT [SECONDS] | status | "
	             "dock-plugin APP\n");
}

static void
catch_cli(id exc, void *arg)
{
	struct cli_context *ctx = arg;
	const char *rs = exc ? mkd_cstr(MID(exc, "reason")) : NULL;
	fprintf(stderr, "%s\n", rs ? rs : "Panel error");
	ctx->rc = 1;
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	struct cli_context ctx = { argc, argv, 0 };

	NSSetUncaughtExceptionHandler(uncaught_handler);
	mkd_try_catch(run_cli, &ctx, catch_cli);
	objc_autoreleasePoolPop(pool);
	return ctx.rc;
}
