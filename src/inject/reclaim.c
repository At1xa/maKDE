#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/mig_errors.h>
#include <mach/notify.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "reclaim.h"
#include "request.h"

extern char **environ;

void
mak4_inject_release_right(task_t task, mach_port_t port)
{
	mach_port_type_t type = 0;

	if (MACH_PORT_VALID(port) &&
	    mach_port_type(task, port, &type) == KERN_SUCCESS &&
	    (type & (MACH_PORT_TYPE_SEND | MACH_PORT_TYPE_SEND_ONCE |
	    MACH_PORT_TYPE_DEAD_NAME)))
		mach_port_deallocate(task, port);
}

static uint64_t
birth(pid_t pid)
{
	struct proc_bsdinfo info;

	if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) !=
	    sizeof(info))
		return 0;
	return info.pbi_start_tvsec * UINT64_C(1000000) +
	    info.pbi_start_tvusec;
}

static int
dead(thread_t thread)
{
	thread_basic_info_data_t info;
	mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
	kern_return_t result;

	result = thread_info(thread, THREAD_BASIC_INFO, (thread_info_t)&info,
	    &count);
	return result == KERN_INVALID_ARGUMENT || result == KERN_TERMINATED ||
	    result == MACH_SEND_INVALID_DEST || result == MACH_RCV_PORT_DIED ||
	    result == MIG_SERVER_DIED ||
	    (result == KERN_SUCCESS && info.run_state == TH_STATE_HALTED);
}

static uint64_t
milliseconds(void)
{
	struct timespec time;

	if (clock_gettime(CLOCK_MONOTONIC, &time))
		return UINT64_MAX;
	return time.tv_sec * UINT64_C(1000) + time.tv_nsec / 1000000;
}

int
mak4_inject_worker_exited(task_t task, mach_port_t remote, unsigned timeout)
{
	mach_port_t worker = MACH_PORT_NULL;
	mach_msg_type_name_t disposition;
	mach_port_type_t type = 0;
	kern_return_t result;
	uint64_t deadline;
	int exited = 0;

	result = mach_port_extract_right(task, remote, MACH_MSG_TYPE_COPY_SEND,
	    &worker, &disposition);
	if (result != KERN_SUCCESS) {
		result = mach_port_type(task, remote, &type);
		return result == KERN_INVALID_NAME ||
		    (result == KERN_SUCCESS &&
		    (type & MACH_PORT_TYPE_DEAD_NAME));
	}
	deadline = milliseconds() + timeout;
	do {
		if ((exited = dead(worker)) || milliseconds() >= deadline)
			break;
		usleep(100);
	} while (1);
	mak4_inject_release_right(mach_task_self(), worker);
	return exited;
}

static int
waitdead(thread_t worker)
{
	union {
		mach_dead_name_notification_t note;
		char bytes[sizeof(mach_dead_name_notification_t) +
		    MAX_TRAILER_SIZE];
	} message;
	mach_port_t receive = MACH_PORT_NULL, previous = MACH_PORT_NULL;
	kern_return_t result;
	int exited = 0;

	if (dead(worker))
		return 1;
	result = mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	    &receive);
	if (result != KERN_SUCCESS)
		return 0;
	result = mach_port_request_notification(mach_task_self(), worker,
	    MACH_NOTIFY_DEAD_NAME, 0, receive, MACH_MSG_TYPE_MAKE_SEND_ONCE,
	    &previous);
	mak4_inject_release_right(mach_task_self(), previous);
	if (result == KERN_SUCCESS) {
		result = mach_msg(&message.note.not_header, MACH_RCV_MSG, 0,
		    sizeof(message), receive, MACH_MSG_TIMEOUT_NONE,
		    MACH_PORT_NULL);
		if (result == MACH_MSG_SUCCESS &&
		    message.note.not_header.msgh_id == MACH_NOTIFY_DEAD_NAME &&
		    message.note.not_port == worker) {
			/* The notification adds one dead-name reference. */
			mak4_inject_release_right(mach_task_self(), worker);
			exited = 1;
		}
	}
	mach_port_mod_refs(mach_task_self(), receive,
	    MACH_PORT_RIGHT_RECEIVE, -1);
	return exited || dead(worker);
}

static thread_t
findthread(task_t task, uint64_t identity)
{
	thread_act_array_t threads;
	mach_msg_type_number_t count, size;
	thread_identifier_info_data_t info;
	thread_t found = MACH_PORT_NULL;
	unsigned i;

	if (task_threads(task, &threads, &count) != KERN_SUCCESS)
		return MACH_PORT_NULL;
	for (i = 0; i < count; i++) {
		size = THREAD_IDENTIFIER_INFO_COUNT;
		if (!found && thread_info(threads[i], THREAD_IDENTIFIER_INFO,
		    (thread_info_t)&info, &size) == KERN_SUCCESS &&
		    info.thread_id == identity)
			found = threads[i];
		else
			mak4_inject_release_right(mach_task_self(),
			    threads[i]);
	}
	mach_vm_deallocate(mach_task_self(), (mach_vm_address_t)threads,
	    count * sizeof(*threads));
	return found;
}

static int
reclaim(task_t task, mach_vm_address_t code,
    mach_vm_size_t code_size, mach_vm_address_t data, mach_vm_size_t data_size,
    mach_port_t offered, uint64_t bootstrap, thread_t local_bootstrap,
    mach_vm_address_t stack,
    mach_vm_size_t stack_size)
{
	struct mak4_inject_request request;
	mach_port_t worker = MACH_PORT_NULL, remote;
	mach_msg_type_name_t disposition;
	mach_vm_size_t actual;
	mach_vm_size_t header = offsetof(struct mak4_inject_request, reply);
	kern_return_t result;
	int reclaimed = 0, cleanup_failed = 0;

	if (data_size < header || !code_size)
		return 1;
	for (;;) {
		actual = 0;
		result = mach_vm_read_overwrite(task, data, header,
		    (mach_vm_address_t)&request, &actual);
		if (result != KERN_SUCCESS || actual != header)
			break;
		/* Wait until pthread_create has released target locks. */
		if (bootstrap || local_bootstrap) {
			thread_t thread;

			if (!request.started) {
				usleep(100000);
				continue;
			}
			thread = local_bootstrap ? local_bootstrap :
			    findthread(task, bootstrap);
			if (!thread)
				break;
			result = thread_terminate(thread);
			if (result != KERN_SUCCESS && !dead(thread)) {
				if (!local_bootstrap)
					mak4_inject_release_right(
					    mach_task_self(), thread);
				usleep(100000);
				continue;
			}
			if (!local_bootstrap)
				mak4_inject_release_right(mach_task_self(),
				    thread);
			if (mach_vm_deallocate(task, stack, stack_size) !=
			    KERN_SUCCESS)
				cleanup_failed = 1;
			bootstrap = 0;
			local_bootstrap = MACH_PORT_NULL;
		}
		if (request.started && request.error) {
			reclaimed = 1;
			break;
		}
		remote = request.workerPort;
		if (MACH_PORT_VALID(remote)) {
			if (mach_port_extract_right(task, remote,
			    MACH_MSG_TYPE_COPY_SEND, &worker, &disposition) ==
			    KERN_SUCCESS) {
				mak4_inject_release_right(task, remote);
				while (!(reclaimed = waitdead(worker)))
					usleep(100000);
			} else if (mak4_inject_worker_exited(task,
			    remote, 0)) {
				mak4_inject_release_right(task, remote);
				reclaimed = 1;
			} else {
				usleep(100000);
				continue;
			}
			break;
		}
		usleep(100000);
	}
	if (reclaimed) {
		mak4_inject_release_right(task, offered);
		result = mach_vm_deallocate(task, code, code_size);
		if (mach_vm_deallocate(task, data, data_size) != KERN_SUCCESS)
			reclaimed = 0;
		if (result != KERN_SUCCESS)
			reclaimed = 0;
	}
	mak4_inject_release_right(mach_task_self(), worker);
	return reclaimed && !cleanup_failed ? 0 : 1;
}

int
mak4_inject_reclaim(pid_t pid, uint64_t identity, mach_vm_address_t code,
    mach_vm_size_t code_size, mach_vm_address_t data, mach_vm_size_t data_size,
    mach_port_t offered, uint64_t bootstrap, mach_vm_address_t stack,
    mach_vm_size_t stack_size)
{
	task_t task = MACH_PORT_NULL;
	int result;

	if (!identity || birth(pid) != identity)
		return 0;
	if (task_for_pid(mach_task_self(), pid, &task) != KERN_SUCCESS)
		return 1;
	if (birth(pid) != identity) {
		mak4_inject_release_right(mach_task_self(), task);
		return 0;
	}
	result = reclaim(task, code, code_size, data, data_size, offered,
	    bootstrap, MACH_PORT_NULL, stack, stack_size);
	mak4_inject_release_right(mach_task_self(), task);
	return !result || birth(pid) != identity ? 0 : 1;
}

static int
defer(const struct mak4_inject_memory *memory)
{
	char executable[PATH_MAX], resolved[PATH_MAX], values[10][32];
	char *arguments[13], *slash;
	const char *override;
	uint32_t capacity = sizeof(executable);
	uint64_t numbers[10];
	thread_identifier_info_data_t info;
	mach_msg_type_number_t count = THREAD_IDENTIFIER_INFO_COUNT;
	posix_spawn_file_actions_t actions;
	posix_spawnattr_t attributes;
	pid_t target, child;
	int result, status;
	unsigned i;

	if (pid_for_task(memory->task, &target) != KERN_SUCCESS || target <= 0)
		return 0;
	if ((override = getenv("MAK4_RECLAIMER")) && *override) {
		if (strlen(override) >= sizeof(resolved))
			return ENAMETOOLONG;
		strcpy(resolved, override);
	} else {
		if (_NSGetExecutablePath(executable, &capacity) ||
		    !realpath(executable, resolved) ||
		    !(slash = strrchr(resolved, '/')))
			return ENOENT;
		if ((size_t)(slash - resolved) + sizeof("/mak4-reclaim") >
		    sizeof(resolved))
			return ENAMETOOLONG;
		strcpy(slash + 1, "mak4-reclaim");
	}
	numbers[0] = target;
	numbers[1] = birth(target);
	numbers[2] = memory->code;
	numbers[3] = memory->code_size;
	numbers[4] = memory->data;
	numbers[5] = memory->data_size;
	numbers[6] = memory->offered;
	numbers[7] = numbers[8] = numbers[9] = 0;
	if (memory->bootstrap) {
		if (thread_info(memory->bootstrap, THREAD_IDENTIFIER_INFO,
		    (thread_info_t)&info, &count) != KERN_SUCCESS)
			return EIO;
		numbers[7] = info.thread_id;
		numbers[8] = memory->stack;
		numbers[9] = memory->stack_size;
	}
	if (!numbers[1])
		return ESRCH;
	arguments[0] = resolved;
	arguments[1] = "--detach";
	for (i = 0; i < 10; i++) {
		snprintf(values[i], sizeof(values[i]), "%llu",
		    (unsigned long long)numbers[i]);
		arguments[i + 2] = values[i];
	}
	arguments[12] = NULL;
	if ((result = posix_spawn_file_actions_init(&actions)))
		return result;
	for (i = 0; i < 3; i++)
		if ((result = posix_spawn_file_actions_addopen(&actions, i,
		    "/dev/null", O_RDWR, 0)))
			goto actions_done;
	if ((result = posix_spawnattr_init(&attributes)))
		goto actions_done;
	result = posix_spawnattr_setflags(&attributes,
	    POSIX_SPAWN_CLOEXEC_DEFAULT);
	if (!result)
		result = posix_spawn(&child, resolved, &actions, &attributes,
		    arguments, environ);
	posix_spawnattr_destroy(&attributes);
	if (!result) {
		do {
			result = waitpid(child, &status, 0) < 0 ? errno : 0;
		} while (result == EINTR);
		if (!result && (!WIFEXITED(status) || WEXITSTATUS(status)))
			result = EIO;
	}
actions_done:
	posix_spawn_file_actions_destroy(&actions);
	return result;
}

static int
finish(const struct mak4_inject_memory *memory)
{
	pid_t pid = 0;
	int result = reclaim(memory->task, memory->code, memory->code_size,
	    memory->data, memory->data_size, memory->offered, 0,
	    memory->bootstrap, memory->stack, memory->stack_size);

	if (result && (pid_for_task(memory->task, &pid) != KERN_SUCCESS ||
	    pid <= 0 || !birth(pid)))
		return 0;
	return result;
}

void
mak4_inject_memory_dispose(struct mak4_inject_memory *memory, int disposition)
{
	uint32_t started = 0;
	mach_vm_size_t actual = 0;
	int result;
	int pending = disposition & MAK4_INJECT_PENDING;

	if (memory->bootstrap && !pending &&
	    (mach_vm_read_overwrite(memory->task, memory->data +
	    offsetof(struct mak4_inject_request, started), sizeof(started),
	    (mach_vm_address_t)&started, &actual) != KERN_SUCCESS ||
	    actual != sizeof(started) || !started))
		pending = 1;
	if (memory->bootstrap && !pending &&
	    thread_terminate(memory->bootstrap) != KERN_SUCCESS &&
	    !dead(memory->bootstrap))
		pending = 1;
	if (pending) {
		if (disposition & MAK4_INJECT_UNCONFIRMED) {
			if (finish(memory))
				fprintf(stderr, "mak4-inject: unconfirmed "
				    "worker cleanup failed\n");
		} else if ((result = defer(memory)))
			fprintf(stderr, "mak4-inject: deferred cleanup "
			    "unavailable: %s\n", strerror(result));
		mak4_inject_release_right(mach_task_self(), memory->bootstrap);
		memory->bootstrap = MACH_PORT_NULL;
		return;
	}
	mak4_inject_release_right(mach_task_self(), memory->bootstrap);
	memory->bootstrap = MACH_PORT_NULL;
	if (memory->stack)
		mach_vm_deallocate(memory->task, memory->stack,
		    memory->stack_size);
	mak4_inject_release_right(memory->task, memory->offered);
	if (memory->code)
		mach_vm_deallocate(memory->task, memory->code,
		    memory->code_size);
	if (memory->data)
		mach_vm_deallocate(memory->task, memory->data,
		    memory->data_size);
}
