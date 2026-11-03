/*
 * Requires stdlib.h, dispatch/dispatch.h, dlfcn.h and
 * CoreFoundation/CoreFoundation.h.
 *
 * A retired runtime unloads its own image, so rebuilt runtimes do not pile up
 * in long-lived owners. dyld unloads only an image without Objective-C metadata
 * or thread-local variables (probed on macOS 14.5); the caller guarantees that
 * nothing outside the image still points into it: hooks restored, its classes'
 * methods pointed elsewhere, observers, timers and sources gone.
 *
 * mak4_unload_later() waits a grace second, in which a thread that loaded a
 * hook's pointer before its restore enters it, and then for the group: every
 * work function and hook call the image runs in it has returned into
 * libdispatch. ready(), on the main queue, then makes the image's last changes
 * and agrees, or refuses because the runtime is on again and the image stays. Otherwise the control port is invalidated and only system functions
 * run, on the main queue, after the main-queue step that queued them has
 * returned: the port is released, then the image drops this reference and the
 * one its load took. A worker that called in holds its own reference until it has
 * copied the reply, so the image outlives that copy.
 */
#ifndef MAK4_INJECT_UNLOAD_H
#define MAK4_INJECT_UNLOAD_H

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

/* On the main queue: the last code of the image that runs. */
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
	/* Committed: no command may run in the image any more. */
	*unload->pending = 2;
	if (unload->port) {
		CFMessagePortInvalidate(unload->port);
		mak4_unload_step(unload->group, (void *)unload->port,
		    (dispatch_function_t)CFRelease);
	}
	mak4_unload_step(unload->group, unload->handle,
	    (dispatch_function_t)dlclose);
	mak4_unload_step(unload->group, unload->handle,
	    (dispatch_function_t)dlclose);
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
 * committed, when the image's entry points must refuse every command.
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
