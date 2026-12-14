#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <libproc.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "compat-server.h"
struct _malloc_zone_t;
extern size_t malloc_zone_pressure_relief(struct _malloc_zone_t *, size_t);
static struct mak4_dock_server *srv;
static const char *svc_name;
static int stopg;
static dispatch_source_t srcs[3];
static void
stop_cli(int st)
{
	int i;
	if (stopg)
		return;
	for (stopg = 1, i = 0; i < 3; i++)
		if (srcs[i]) {
			dispatch_source_cancel(srcs[i]);
			dispatch_release(srcs[i]);
			srcs[i] = 0;
		}
	mak4_dock_server_stop(srv);
	srv = 0;
	fflush(stdout);
	_exit(st);
}
static void
fail_out(void)
{
	dispatch_async(dispatch_get_main_queue(), ^{
	  stop_cli(1);
	});
}
static void
on_ev(const char *ev, void *ctx)
{
	(void)ctx;
	if (!strcmp(ev, "listening")) {
		fprintf(stderr, "mak4-dockd: listening on %s\n", svc_name);
		fflush(stderr);
	}
	if (printf("{\"event\":\"%s\"}\n", ev) < 0 || fflush(stdout))
		fail_out();
}
static void
on_badge(int pid, const char *lbl, int ver, void *ctx)
{
	char path[PROC_PIDPATHINFO_MAXSIZE];
	const char *ev = lbl                                       ? "set" :
	                 proc_pidpath(pid, path, sizeof(path)) > 0 ? "clear" :
	                                                             "exit";
	const unsigned char *p = (const unsigned char *)lbl;
	int ok = printf("{\"pid\":%d,\"pidVersion\":%d,\"label\":%s", pid, ver,
	                lbl ? "\"" : "null") >= 0;
	(void)ctx;
	for (; ok && lbl && *p; p++)
		ok = *p == '"' || *p == '\\' ? printf("\\%c", (char)*p) >= 0 :
		     *p < 0x20 ? printf("\\u%04x", (unsigned)*p) >= 0 :
		                 putchar((int)*p) != EOF;
	if (!ok || (lbl && putchar('"') == EOF) ||
	    printf(",\"event\":\"%s\"}\n", ev) < 0 || fflush(stdout))
		fail_out();
}
int
main(int argc, char **argv)
{
	static const int sn[2] = { SIGTERM, SIGINT };
	const char *pe;
	int err = 0, i;
	if (argc != 2) {
		fprintf(stderr, "usage: %s SERVICE_NAME\n", argv[0]);
		return 2;
	}
	svc_name = argv[1];
	signal(SIGPIPE, SIG_IGN);
	setvbuf(stdout, 0, _IOLBF, 0);
	for (i = 0; i < 2; i++)
		signal(sn[i], SIG_IGN),
			srcs[i] = dispatch_source_create(
				DISPATCH_SOURCE_TYPE_SIGNAL, (uintptr_t)sn[i],
				0, dispatch_get_main_queue()),
			dispatch_source_set_event_handler(srcs[i],
			                                  ^{
							    stop_cli(0);
							  }),
			dispatch_resume(srcs[i]);
	if (!(srv = mak4_dock_server_start(svc_name, on_ev, on_badge, 0,
	                                   &err)))
		return fprintf(stderr, "mak4-dockd: start failed (%d)\n", err),
		       err == EINVAL ? 2 : 1;
	if ((pe = getenv("MAK4_DOCK_PARENT_PID"))) {
		char *end = 0;
		long pr = strtol(pe, &end, 10);
		if (!end || *end || pr <= 1 || pr > INT32_MAX ||
		    pr != getppid() ||
		    !(srcs[2] = dispatch_source_create(
			      DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)pr,
			      DISPATCH_PROC_EXIT,
			      dispatch_get_main_queue()))) {
			fprintf(stderr, "mak4-dockd: invalid parent\n");
			stop_cli(1);
		}
		dispatch_source_set_event_handler(srcs[2], ^{
		  stop_cli(0);
		});
		dispatch_source_set_registration_handler(srcs[2], ^{
		  if (getppid() != (pid_t)pr)
			  stop_cli(0);
		});
		dispatch_resume(srcs[2]);
	}
	malloc_zone_pressure_relief(NULL, 0);
	CFRunLoopRun();
	stop_cli(1);
	return 1;
}
