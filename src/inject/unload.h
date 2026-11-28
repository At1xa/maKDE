/* Requires stdlib.h, dispatch/dispatch.h, dlfcn.h, CoreFoundation/CoreFoundation.h. */
#ifndef MAK4_INJECT_UNLOAD_H
#define MAK4_INJECT_UNLOAD_H

static dispatch_group_t mak4_unload_completion;
static const void *mak4_unload_address;
static CFMessagePortRef mak4_unload_port;

__attribute__((destructor)) static void mak4_unload_dispose(void) {
	if (mak4_unload_port) { CFMessagePortInvalidate(mak4_unload_port); CFRelease(mak4_unload_port); }
	if (mak4_unload_completion) dispatch_release(mak4_unload_completion);
}

static inline int mak4_unload_rearm(int *pending) {
	Dl_info info;
	if (*pending != 2) return 1;
	if (!mak4_unload_completion || dispatch_group_wait(mak4_unload_completion, DISPATCH_TIME_NOW)) return 0;
	if (!dladdr(mak4_unload_address, &info) || !info.dli_fname || !dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD)) return 0;
	dispatch_release(mak4_unload_completion);
	mak4_unload_completion = NULL; mak4_unload_port = NULL; *pending = 0;
	return 1;
}

static inline int mak4_unload_rearm_port(int *pending, CFMessagePortRef *port, void (*listen)(void)) {
	if (*pending != 2) return 1;
	if (!mak4_unload_rearm(pending)) return 0;
	if (!*port || !CFMessagePortIsValid(*port)) { if (*port) CFRelease(*port); *port = NULL; listen(); }
	return 1;
}

struct mak4_unload {
	const void *address; CFMessagePortRef port; dispatch_group_t group; int (*ready)(void); int *pending; void *handle;
};

static inline void mak4_unload_step(dispatch_group_t group, void *context, dispatch_function_t step) {
	if (group) dispatch_group_notify_f(group, dispatch_get_main_queue(), context, step);
	else dispatch_async_f(dispatch_get_main_queue(), context, step);
}

static void mak4_unload_now(void *context) {
	struct mak4_unload *u = (struct mak4_unload *)context;
	if (u->ready && !u->ready()) { *u->pending = 0; dlclose(u->handle); free(u); return; }
	mak4_unload_completion = dispatch_group_create();
	mak4_unload_address = u->address; mak4_unload_port = u->port;
	dispatch_group_enter(mak4_unload_completion); dispatch_retain(mak4_unload_completion);
	*u->pending = 2;
	/* Pass system symbols directly: the dylib unmaps before the final steps run. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wcast-function-type-mismatch"
	mak4_unload_step(u->group, u->handle, (dispatch_function_t)dlclose);
	mak4_unload_step(u->group, u->handle, (dispatch_function_t)dlclose);
	mak4_unload_step(u->group, mak4_unload_completion, (dispatch_function_t)dispatch_group_leave);
	mak4_unload_step(u->group, mak4_unload_completion, (dispatch_function_t)dispatch_release);
#pragma clang diagnostic pop
	free(u);
}

static void mak4_unload_wait(void *context) {
	struct mak4_unload *u = (struct mak4_unload *)context;
	if (u->group) dispatch_group_notify_f(u->group, dispatch_get_main_queue(), u, mak4_unload_now);
	else mak4_unload_now(u);
}

static inline int mak4_unload_later(const void *address, CFMessagePortRef port, dispatch_group_t group, int (*ready)(void), int *pending) {
	struct mak4_unload *u;
	Dl_info info;
	void *handle;
	if (*pending) return 1;
	if (!dladdr(address, &info) || !info.dli_fname || !(handle = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD))) return 0;
	if (!(u = (struct mak4_unload *)calloc(1, sizeof(*u)))) return dlclose(handle), 0;
	*u = (struct mak4_unload){ address, port, group, ready, pending, handle };
	*pending = 1;
	dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), u, mak4_unload_wait);
	return 1;
}

#endif
