/* WindowServer's file request channel, and retirement of its loaded image. */
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <limits.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../inject/calls.h"
#include "../inject/unload.h"
#include "server-channel.h"

struct Request {
	char *command, *report;
};
static char requestpath[PATH_MAX], assets[PATH_MAX], lastid[128];
static int (*execute)(const char *, const char *, const char *);
static dispatch_source_t source;
static dispatch_queue_t queue;
static int directory = -1, stopping, pending;

static int
line(FILE *file, char *text, size_t size)
{
	char *end;

	if (!fgets(text, (int)size, file) || !(end = strchr(text, '\n')))
		return 0;
	*end = '\0';
	return 1;
}

static void
run(void *context)
{
	struct Request *request = context;

	execute(request->command, assets, request->report);
	free(request->command);
	free(request->report);
	free(request);
	dispatch_group_leave(mak4_calls());
}

static void
serve(void *context)
{
	struct Request *request;
	char id[128], command[1024], report[PATH_MAX], ack[PATH_MAX + 4];
	FILE *file;

	(void)context;
	if (__atomic_load_n(&stopping, __ATOMIC_RELAXED) ||
	    !(file = fopen(requestpath, "r")))
		return;
	if (!line(file, id, sizeof(id)) ||
	    !line(file, command, sizeof(command)) ||
	    !line(file, report, sizeof(report)) || !strcmp(id, lastid)) {
		fclose(file);
		return;
	}
	fclose(file);
	request = calloc(1, sizeof(*request));
	if (!request)
		abort();
	request->command = strdup(command);
	request->report = strdup(report);
	if (!request->command || !request->report)
		abort();
	strlcpy(lastid, id, sizeof(lastid));
	snprintf(ack, sizeof(ack), "%s.ack", report);
	if ((file = fopen(ack, "w")))
		fclose(file);
	dispatch_group_enter(mak4_calls());
	dispatch_async_f(dispatch_get_main_queue(), request, run);
}

static void
cancelled(void *context)
{
	(void)context;
	close(directory);
	directory = -1;
	dispatch_release(source);
	source = NULL;
	dispatch_release(queue);
	queue = NULL;
	dispatch_group_leave(mak4_calls());
}

void
mak4_server_channel_listen(int (*handler)(const char *, const char *,
                                          const char *))
{
	Dl_info info;
	char path[PATH_MAX], *slash, *dot;
	FILE *file;

	if (!dladdr((void *)mak4_server_channel_listen, &info) ||
	    !info.dli_fname)
		return;
	execute = handler;
	strlcpy(path, info.dli_fname, sizeof(path));
	dot = strrchr(path, '.');
	if (!dot)
		return;
	*dot = '\0';
	snprintf(requestpath, sizeof(requestpath), "%s.request", path);
	if ((file = fopen(requestpath, "r"))) {
		line(file, lastid, sizeof(lastid));
		fclose(file);
	}
	slash = strrchr(path, '/');
	if (!slash)
		return;
	*slash = '\0';
	snprintf(assets, sizeof(assets), "%s/oxygen", path);
	if ((directory = open(path, O_EVTONLY)) < 0)
		return;
	queue = dispatch_queue_create("org.mak4.menubar", NULL);
	source = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE, directory,
	                                DISPATCH_VNODE_WRITE, queue);
	if (!source)
		abort();
	dispatch_source_set_event_handler_f(source, serve);
	dispatch_source_set_cancel_handler_f(source, cancelled);
	dispatch_group_enter(mak4_calls());
	dispatch_resume(source);
}

int
mak4_server_channel_closed(void)
{
	return pending;
}

int
mak4_server_channel_retire(int (*ready)(void))
{
	if (!pending && source) {
		__atomic_store_n(&stopping, 1, __ATOMIC_RELAXED);
		dispatch_source_cancel(source);
	}
	return mak4_unload_later((void *)mak4_server_channel_listen, NULL,
	                         mak4_calls(), ready, &pending);
}

/* Registered classes remain valid after the implementation image leaves. */
void
mak4_server_class_restore(void *value)
{
	Class class = value, parent = class_getSuperclass(class);
	Method *methods, inherited;
	unsigned count, i;
	SEL selector;

	methods = class_copyMethodList(class, &count);
	for (i = 0; i < count; i++) {
		selector = method_getName(methods[i]);
		inherited = class_getInstanceMethod(parent, selector);
		if (inherited)
			class_replaceMethod(
			    class, selector,
			    method_getImplementation(inherited),
			    method_getTypeEncoding(inherited));
	}
	free(methods);
}
