/*
 * Requires stdlib.h, dispatch/dispatch.h, dlfcn.h and
 * CoreFoundation/CoreFoundation.h.
 *
 * A retired runtime unloads its own image, so rebuilt runtimes do not pile up
 * in long-lived owners. dyld unloads an image without Objective-C metadata
 * or thread-local variables (probed on macOS 14.5); the caller guarantees that
 * nothing outside the image still points into it: hooks restored, its classes'
 * methods pointed elsewhere, observers, timers and sources gone.
 *
 * mak4_unload_later() waits a grace second, in which a thread that loaded a
 * hook's pointer before its restore enters it, and then for the group: every
 * work function and hook call the image runs in it has returned into
 * libdispatch. ready(), on the main queue, then makes the image's last changes
 * and agrees, or refuses because the runtime is on again and the image stays.
 * System functions then drop the two image references on the main queue,
 * after the step that queued them has returned. Actual unmapping runs the
 * destructor to invalidate the port; a resident image keeps the port so a new
 * command can re-arm it after both closes finish. A worker holds its own
 * reference until it has copied the reply.
 */
#ifndef MAK4_INJECT_UNLOAD_H
#define MAK4_INJECT_UNLOAD_H

static dispatch_group_t mak4_unload_completion;
static const void *mak4_unload_address;
static CFMessagePortRef mak4_unload_port;

/* The queued system callbacks own a reference even if dlclose unmaps us. */
__attribute__((destructor)) static void
mak4_unload_dispose(void)
{
	if (mak4_unload_port) {
		CFMessagePortInvalidate(mak4_unload_port);
		CFRelease(mak4_unload_port);
	}
	if (mak4_unload_completion)
		dispatch_release(mak4_unload_completion);
}

/* Main queue only. A resident image may accept calls after both closes. */
static inline int
mak4_unload_rearm(int *pending)
{
	Dl_info info;

	if (*pending != 2)
		return 1;
	if (!mak4_unload_completion ||
	    dispatch_group_wait(mak4_unload_completion, DISPATCH_TIME_NOW))
		return 0;
	/* Replace the runtime's load reference consumed by retirement. */
	if (!dladdr(mak4_unload_address, &info) || !info.dli_fname ||
	    !dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD))
		return 0;
	dispatch_release(mak4_unload_completion);
	mak4_unload_completion = NULL;
	mak4_unload_port = NULL;
	*pending = 0;
	return 1;
}

static inline int
mak4_unload_rearm_port(int *pending, CFMessagePortRef *port,
    void (*listen)(void))
{
	if (*pending != 2)
		return 1;
	if (!mak4_unload_rearm(pending))
		return 0;
	if (!*port || !CFMessagePortIsValid(*port)) {
		if (*port)
			CFRelease(*port);
		*port = NULL;
		listen();
	}
	return 1;
}

struct mak4_unload {
	const void *address;
	CFMessagePortRef port;
	dispatch_group_t group;
	int (*ready)(void);
	int *pending;
	void *handle;
};

static inline void
mak4_unload_step(dispatch_group_t group, void *context,
    dispatch_function_t step)
{
	if (group)
		dispatch_group_notify_f(group, dispatch_get_main_queue(),
		    context, step);
	else
		dispatch_async_f(dispatch_get_main_queue(), context, step);
}

/* On the main queue: only system callbacks and the destructor follow. */
static void
mak4_unload_now(void *context)
{
	struct mak4_unload *unload = (struct mak4_unload *)context;

	if (unload->ready && !unload->ready()) {
		*unload->pending = 0;
		dlclose(unload->handle);
		free(unload);
		return;
	}
	/* Commands refuse re-entry until the system callbacks finish. */
	mak4_unload_completion = dispatch_group_create();
	mak4_unload_address = unload->address;
	mak4_unload_port = unload->port;
	dispatch_group_enter(mak4_unload_completion);
	dispatch_retain(mak4_unload_completion);
	*unload->pending = 2;
	/* A resident image needs its port to receive the next re-arm command.
	 * Actual unmapping invalidates it in the destructor, on this queue. */
	mak4_unload_step(unload->group, unload->handle,
	    (dispatch_function_t)dlclose);
	mak4_unload_step(unload->group, unload->handle,
	    (dispatch_function_t)dlclose);
	mak4_unload_step(unload->group, mak4_unload_completion,
	    (dispatch_function_t)dispatch_group_leave);
	mak4_unload_step(unload->group, mak4_unload_completion,
	    (dispatch_function_t)dispatch_release);
	free(unload);
}

static void
mak4_unload_wait(void *context)
{
	struct mak4_unload *unload = (struct mak4_unload *)context;

	if (unload->group)
		dispatch_group_notify_f(unload->group,
		    dispatch_get_main_queue(), unload, mak4_unload_now);
	else
		mak4_unload_now(unload);
}

/*
 * Schedules the unload of the image holding address, once: *pending, in
 * the image, is 1 while scheduled, back to 0 when cancelled and 2 once
 * committed. Entry points on the main queue use mak4_unload_rearm() before
 * accepting a new command. The port stays available to re-arm a resident
 * image; actual unmapping invalidates and releases it in the destructor.
 * port, group and ready may be NULL. Returns 0 when the image cannot be
 * found.
 */
static inline int
mak4_unload_later(const void *address, CFMessagePortRef port,
    dispatch_group_t group, int (*ready)(void), int *pending)
{
	struct mak4_unload *unload;
	Dl_info info;
	void *handle;

	if (*pending)
		return 1;
	if (!dladdr(address, &info) || !info.dli_fname)
		return 0;
	handle = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD);
	if (!handle)
		return 0;
	unload = (struct mak4_unload *)calloc(1, sizeof(*unload));
	if (!unload) {
		dlclose(handle);
		return 0;
	}
	unload->address = address;
	unload->port = port;
	unload->group = group;
	unload->ready = ready;
	unload->pending = pending;
	*pending = 1;
	unload->handle = handle;
	dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC),
	    dispatch_get_main_queue(), unload, mak4_unload_wait);
	return 1;
}

#endif
