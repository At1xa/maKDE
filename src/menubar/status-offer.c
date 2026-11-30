#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <sys/types.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "../inject/task-port.h"
#include "status-offer.h"

static double
milliseconds(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000.0 + t.tv_nsec / 1000000.0;
}

static kern_return_t
porttable(task_t task, ipc_info_name_array_t *names,
    mach_msg_type_number_t *count)
{
	ipc_info_space_t info;
	ipc_info_tree_name_array_t tree;
	mach_msg_type_number_t trees;
	kern_return_t result;

	result = mach_port_space_info(task, &info, names, count, &tree, &trees);
	if (result == KERN_SUCCESS && trees)
		vm_deallocate(mach_task_self(), (vm_address_t)tree,
		    trees * sizeof(*tree));
	return result;
}

static kern_return_t
existing(task_t task, mach_port_t host, mach_port_t *remote)
{
	ipc_info_name_array_t names;
	mach_msg_type_number_t count, i;
	mach_msg_type_name_t disposition;
	mach_port_t extracted;
	natural_t object = 0;
	kern_return_t result;

	result = porttable(mach_task_self(), &names, &count);
	if (result != KERN_SUCCESS)
		return result;
	for (i = 0; i < count; i++)
		if (names[i].iin_name == host &&
		    (names[i].iin_type & MACH_PORT_TYPE_SEND)) {
			object = names[i].iin_object;
			break;
		}
	vm_deallocate(mach_task_self(), (vm_address_t)names,
	    count * sizeof(*names));
	if (!object)
		return KERN_INVALID_NAME;
	result = porttable(task, &names, &count);
	if (result != KERN_SUCCESS)
		return result;
	result = KERN_INVALID_NAME;
	for (i = 0; i < count; i++) {
		/* Copying an unrelated guarded send right can kill the caller. */
		if (!(names[i].iin_type & MACH_PORT_TYPE_SEND) ||
		    names[i].iin_object != object ||
		    mach_port_extract_right(task, names[i].iin_name,
		    MACH_MSG_TYPE_COPY_SEND,
		    &extracted, &disposition) != KERN_SUCCESS)
			continue;
		if (extracted == host &&
		    disposition == MACH_MSG_TYPE_PORT_SEND) {
			result = mach_port_mod_refs(task, names[i].iin_name,
			    MACH_PORT_RIGHT_SEND, 1);
			if (result == KERN_SUCCESS)
				*remote = names[i].iin_name;
		}
		mach_port_deallocate(mach_task_self(), extracted);
		if (result == KERN_SUCCESS)
			break;
	}
	vm_deallocate(mach_task_self(), (vm_address_t)names,
	    count * sizeof(*names));
	return result;
}

kern_return_t
mak4_status_offer(pid_t pid, const char *service,
    int (^bind)(mach_port_t, task_t, int *))
{
	mach_port_t task = MACH_PORT_NULL, host = MACH_PORT_NULL, remote;
	mach_port_t extracted;
	mach_msg_type_name_t type;
	kern_return_t result;
	unsigned i;
	int bound, owned = 0;
	const char *profile = getenv("MAK4_TIMING");
	int timing = profile && *profile;
	double start = timing ? milliseconds() : 0, binding = 0;

	if (!bind || pid <= 0)
		return KERN_INVALID_ARGUMENT;
	result = bootstrap_look_up(bootstrap_port, service, &host);
	if (result != KERN_SUCCESS)
		return result;
	result = mak4_task_for_pid(pid, &task);
	if (result != KERN_SUCCESS)
		goto done;
	for (i = 0; i < 128; i++) {
		result = mach_port_allocate(task, MACH_PORT_RIGHT_DEAD_NAME,
		    &remote);
		if (result != KERN_SUCCESS)
			break;
		mach_port_deallocate(task, remote);
		result = mach_port_insert_right(task, remote, host,
		    MACH_MSG_TYPE_COPY_SEND);
		if (result == KERN_RIGHT_EXISTS) {
			if (pid == getpid()) {
				remote = host;
				result = mach_port_mod_refs(task, remote,
				    MACH_PORT_RIGHT_SEND, 1);
			} else
				result = existing(task, host, &remote);
			break;
		}
		if (result != KERN_NAME_EXISTS && result != KERN_RIGHT_EXISTS)
			break;
	}
	if (result != KERN_SUCCESS)
		goto done;
	if (timing)
		binding = milliseconds();
	bound = bind(remote, task, &owned);
	result = bound > 0 ? KERN_SUCCESS : KERN_FAILURE;
	/* Completion ownership and pending work outlive this callback. */
	if (owned || bound < 0)
		goto done;
	/* The target may release the name before the controller returns. */
	if (mach_port_extract_right(task, remote, MACH_MSG_TYPE_COPY_SEND,
	    &extracted, &type) == KERN_SUCCESS) {
		if (extracted == host && type == MACH_MSG_TYPE_PORT_SEND)
			mach_port_deallocate(task, remote);
		mach_port_deallocate(mach_task_self(), extracted);
	}
done:
	if (timing)
		fprintf(stderr, "status offer pid %d: prepare %.3f bind %.3f "
		    "total %.3f ms\n", pid, binding ? binding - start : 0,
		    binding ? milliseconds() - binding : 0,
		    milliseconds() - start);
	if (MACH_PORT_VALID(task))
		mach_port_deallocate(mach_task_self(), task);
	mach_port_deallocate(mach_task_self(), host);
	return result;
}
