#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/inject/unload.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static int pending = 1, later_calls;
static void *handle;

static int
later_ready(void)
{
	later_calls++;
	return 1;
}

static void
completed(void *context)
{
	(void)context;
	CHECK(pending == 2);
	CHECK(mak4_unload_rearm(&pending));
	CHECK(pending == 0);
	CHECK(dlclose(handle) == 0);
	puts("PASS: re-arm refuses in-flight closes and accepts completion");
	exit(0);
}

static void
blocked(void *context)
{
	(void)context;
	CHECK(pending == 2);
	CHECK(!mak4_unload_rearm(&pending));
	CHECK(pending == 2);
	dispatch_async_f(dispatch_get_main_queue(), NULL, completed);
}

static int
ready(void)
{
	/* This runs ahead of the system callbacks queued by unload_now. */
	dispatch_async_f(dispatch_get_main_queue(), NULL, blocked);
	return 1;
}

int
main(void)
{
	struct mak4_unload *unload, *stale;
	Dl_info info;

	/* System images outlive our references. */
	CHECK(dladdr((const void *)malloc, &info));
	CHECK((handle = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD)));
	CHECK(dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD));

	pending = 0;
	CHECK(mak4_unload_later((void *)malloc, NULL, NULL, later_ready,
	                        &pending));
	CHECK(pending == 1);
	CHECK((stale = calloc(1, sizeof(*stale))));
	stale->address = (const void *)malloc;
	CHECK((stale->handle =
	               dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD)));
	stale->pending = &pending;
	stale->ready = later_ready;
	stale->gen = mak4_ug;
	CHECK(mak4_unload_rearm(&pending) && pending == 0);
	dispatch_async_f(dispatch_get_main_queue(), stale, mak4_unload_wait);
	CHECK(!later_calls);

	CHECK((unload = calloc(1, sizeof(*unload))));
	unload->address = (const void *)malloc;
	unload->handle = handle;
	unload->pending = &pending;
	unload->ready = ready;
	unload->gen = mak4_ug;
	dispatch_async_f(dispatch_get_main_queue(), unload, mak4_unload_now);
	dispatch_main();
}
