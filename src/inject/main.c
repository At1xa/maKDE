/* Native Apple-silicon loader. Never suspends or modifies existing threads. */
#include <dlfcn.h>
#include <limits.h>
#include <mach-o/dyld_images.h>
#include <mach/arm/thread_status.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "api.h"
#include "launch.h"
#include "reclaim.h"
#include "request.h"

extern const unsigned char mak4_bootstrap[], mak4_worker[], mak4_bootstrap_end[];

typedef struct mak4_inject_request Request;
typedef char check_lookup[offsetof(Request, lookup) == 80 ? 1 : -1];
typedef char check_worker[offsetof(Request, workerPort) == 152 ? 1 : -1];
typedef char check_reply[offsetof(Request, reply) == 168 ? 1 : -1];
typedef char check_size[sizeof(Request) == 4264 ? 1 : -1];

struct task_entry {
	pid_t pid;
	task_t task;
};

static pthread_mutex_t task_lock = PTHREAD_MUTEX_INITIALIZER;
static struct task_entry *tasks;
static size_t ntasks, cap_tasks;

static pthread_once_t local_once = PTHREAD_ONCE_INIT;
static struct dyld_all_image_infos local_images;
static int local_ok;
static char local_err[256];

static void
set_err(char *err, size_t cap, const char *fmt, ...)
{
	va_list ap;

	if (!err || !cap)
		return;
	va_start(ap, fmt);
	vsnprintf(err, cap, fmt, ap);
	va_end(ap);
}

static int
check_kr(kern_return_t kr, const char *op, char *err, size_t cap)
{
	if (kr == KERN_SUCCESS)
		return 0;
	set_err(err, cap, "%s: %s", op, mach_error_string(kr));
	return -1;
}

static int
read_remote(task_t task, mach_vm_address_t addr, void *out, size_t size,
    char *err, size_t cap)
{
	mach_vm_size_t actual = 0;
	kern_return_t kr = mach_vm_read_overwrite(task, addr, size,
	    (mach_vm_address_t)out, &actual);

	if (kr != KERN_SUCCESS) {
		set_err(err, cap, "read target at %llu (%zu bytes): %s",
		    (unsigned long long)addr, size, mach_error_string(kr));
		return -1;
	}
	if (actual != size) {
		set_err(err, cap, "short target read");
		return -1;
	}
	return 0;
}

static int
read_images(task_t task, struct dyld_all_image_infos *out, char *err,
    size_t cap)
{
	task_dyld_info_data_t info;
	mach_msg_type_number_t count = TASK_DYLD_INFO_COUNT;
	size_t prefix = offsetof(struct dyld_all_image_infos,
	    sharedCacheBaseAddress) + sizeof(uintptr_t);

	memset(&info, 0, sizeof(info));
	if (check_kr(task_info(task, TASK_DYLD_INFO, (task_info_t)&info,
	    &count), "TASK_DYLD_INFO", err, cap) != 0)
		return -1;
	if (info.all_image_info_format != TASK_DYLD_ALL_IMAGE_INFO_64 ||
	    info.all_image_info_size < prefix) {
		set_err(err, cap, "unsupported target dyld information");
		return -1;
	}
	memset(out, 0, sizeof(*out));
	if (read_remote(task, info.all_image_info_addr, out, prefix,
	    err, cap) != 0)
		return -1;
	if (out->version < 15) {
		set_err(err, cap, "unsupported dyld version");
		return -1;
	}
	return 0;
}

static void
init_local(void)
{
	local_ok = read_images(mach_task_self(), &local_images, local_err,
	    sizeof(local_err)) == 0;
}

static int
resolve_symbol(const char *name, int64_t delta, uint64_t *out, char *err,
    size_t cap)
{
	void *p = dlsym(RTLD_DEFAULT, name);

	if (!p) {
		set_err(err, cap, "missing symbol: %s", name);
		return -1;
	}
	*out = (uint64_t)((int64_t)(uint64_t)ptrauth_strip(p,
	    ptrauth_key_function_pointer) + delta);
	return 0;
}

static uint64_t
now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static size_t
append_str(char *buf, size_t *pos, const char *s)
{
	size_t off = *pos;
	size_t len = strlen(s) + 1;

	memcpy(buf + off, s, len);
	*pos += len;
	return off;
}

static int
load_dylib(task_t task, int64_t delta, const char *path, const char *command,
    const char *argument, const char *token1, const char *token2,
    const char *entry, int existing_only, uint32_t offered, int *owned,
    char *reply, size_t reply_cap, char *err, size_t err_cap)
{
	mach_vm_address_t code = 0, data = 0, stack = 0;
	thread_t thread = MACH_PORT_NULL;
	int launched = 0, safe = 0, unconfirmed = 1;
	const size_t code_size = (size_t)(mak4_bootstrap_end - mak4_bootstrap);
	const size_t stack_size = 64 * 1024;
	size_t data_size, pos;
	char *payload;
	Request req;
	size_t off_path, off_cmd, off_arg, off_tok1, off_tok2, off_entry;
	arm_thread_state64_t state, remote_state;
	mach_msg_type_number_t state_count = ARM_THREAD_STATE64_COUNT;
	thread_act_array_t target_threads = NULL;
	mach_msg_type_number_t target_count = 0;
	kern_return_t conv;
	void *pc;
	uint64_t deadline, pause_us;

	if (owned)
		*owned = 1;
	data_size = sizeof(Request) + strlen(path) + strlen(command) +
	    strlen(argument) + strlen(token1) + strlen(token2) +
	    strlen(entry) + 6;
	payload = calloc(1, data_size);
	if (!payload) {
		set_err(err, err_cap, "out of memory");
		goto cleanup;
	}
	pos = sizeof(Request);
	off_path = append_str(payload, &pos, path);
	off_cmd = append_str(payload, &pos, command);
	off_arg = append_str(payload, &pos, argument);
	off_tok1 = append_str(payload, &pos, token1);
	off_tok2 = append_str(payload, &pos, token2);
	off_entry = append_str(payload, &pos, entry);

	if (check_kr(mach_vm_allocate(task, &code, code_size,
	        VM_FLAGS_ANYWHERE), "allocate code", err, err_cap) != 0 ||
	    check_kr(mach_vm_allocate(task, &data, data_size,
	        VM_FLAGS_ANYWHERE), "allocate request", err, err_cap) != 0 ||
	    check_kr(mach_vm_allocate(task, &stack, stack_size,
	        VM_FLAGS_ANYWHERE), "allocate stack", err, err_cap) != 0 ||
	    check_kr(mach_vm_write(task, code, (vm_offset_t)mak4_bootstrap,
	        (mach_msg_type_number_t)code_size), "write code",
	        err, err_cap) != 0 ||
	    check_kr(mach_vm_protect(task, code, code_size, 0,
	        VM_PROT_READ | VM_PROT_EXECUTE), "protect code RX",
	        err, err_cap) != 0)
		goto cleanup;

	memset(&req, 0, sizeof(req));
	if (resolve_symbol("pthread_create_from_mach_thread", delta,
	        &req.create, err, err_cap) != 0 ||
	    resolve_symbol("dlopen", delta, &req.open, err, err_cap) != 0 ||
	    resolve_symbol("pthread_detach", delta, &req.detach,
	        err, err_cap) != 0 ||
	    resolve_symbol("pthread_self", delta, &req.self,
	        err, err_cap) != 0 ||
	    resolve_symbol("dlsym", delta, &req.lookup, err, err_cap) != 0 ||
	    resolve_symbol("dlclose", delta, &req.close, err, err_cap) != 0 ||
	    resolve_symbol("mach_thread_self", delta, &req.machThread,
	        err, err_cap) != 0)
		goto cleanup;
	if (*token1 || *token2) {
		if (resolve_symbol("sandbox_extension_consume", delta,
		    &req.consume, err, err_cap) != 0)
			goto cleanup;
		req.token1 = *token1 ? data + off_tok1 : 0;
		req.token2 = *token2 ? data + off_tok2 : 0;
	}
	req.worker = code + (uint64_t)(mak4_worker - mak4_bootstrap);
	req.path = data + off_path;
	req.command = *command ? data + off_cmd : 0;
	req.argument = data + off_arg;
	req.entry = data + off_entry;
	req.mode = existing_only || strcmp(command, "verify") == 0 ||
	    strcmp(command, "restore") == 0 || strcmp(command, "release") == 0;
	memcpy(payload, &req, sizeof(req));

	if (check_kr(mach_vm_write(task, data, (vm_offset_t)payload,
	    (mach_msg_type_number_t)data_size), "write request",
	    err, err_cap) != 0)
		goto cleanup;

	memset(&state, 0, sizeof(state));
	memset(&remote_state, 0, sizeof(remote_state));
	state.__x[0] = data;
	arm_thread_state64_set_sp(state, stack + stack_size - 16);
	pc = ptrauth_sign_unauthenticated((void *)(uintptr_t)code,
	    ptrauth_key_function_pointer, 0);
	arm_thread_state64_set_pc_fptr(state, pc);
	if (check_kr(task_threads(task, &target_threads, &target_count),
	    "target threads", err, err_cap) != 0)
		goto cleanup;
	conv = target_count ? thread_convert_thread_state(target_threads[0],
	    THREAD_CONVERT_THREAD_STATE_FROM_SELF, ARM_THREAD_STATE64,
	    (thread_state_t)&state, ARM_THREAD_STATE64_COUNT,
	    (thread_state_t)&remote_state, &state_count) : KERN_FAILURE;
	for (mach_msg_type_number_t i = 0; i < target_count; ++i)
		mak4_inject_release_right(mach_task_self(), target_threads[i]);
	mach_vm_deallocate(mach_task_self(), (mach_vm_address_t)target_threads,
	    target_count * sizeof(thread_t));
	if (check_kr(conv, "convert target thread state", err, err_cap) != 0 ||
	    check_kr(thread_create_running(task, ARM_THREAD_STATE64,
	        (thread_state_t)&remote_state, state_count, &thread),
	        "start bootstrap", err, err_cap) != 0)
		goto cleanup;

	launched = 1;
	deadline = now_ns() + 10000000000ULL;
	pause_us = 100;
	for (;;) {
		struct timespec ts;
		if (read_remote(task, data, &req, offsetof(Request, reply),
		    err, err_cap) != 0)
			goto cleanup;
		if (req.started && req.error) {
			safe = 1;
			set_err(err, err_cap, "pthread creation failed: %u",
			    req.error);
			goto cleanup;
		}
		if (req.done)
			break;
		if (now_ns() >= deadline) {
			set_err(err, err_cap,
			    "load timed out before target worker completion");
			goto cleanup;
		}
		ts.tv_sec = 0;
		ts.tv_nsec = (long)(pause_us * 1000);
		nanosleep(&ts, NULL);
		pause_us = pause_us * 2 < 1000 ? pause_us * 2 : 1000;
	}
	safe = mak4_inject_worker_exited(task, req.workerPort, 20);
	if (safe)
		mak4_inject_release_right(task, req.workerPort);
	if (req.workerError) {
		set_err(err, err_cap, "native worker failed at stage %u",
		    req.workerError);
		goto cleanup;
	}
	if (!req.handle) {
		set_err(err, err_cap, "runtime unavailable: %s", path);
		goto cleanup;
	}
	if (read_remote(task, data + offsetof(Request, reply), req.reply,
	    sizeof(req.reply), err, err_cap) != 0)
		goto cleanup;
	req.reply[sizeof(req.reply) - 1] = '\0';
	if (reply && reply_cap)
		snprintf(reply, reply_cap, "%s", req.reply);
	unconfirmed = 0;

cleanup:
	free(payload);
	{
		struct mak4_inject_memory mem = {
			task, thread, code, data, stack,
			code_size, data_size, stack_size, offered
		};
		mak4_inject_memory_dispose(&mem,
		    (launched && !safe ? MAK4_INJECT_PENDING : 0) |
		    (unconfirmed ? MAK4_INJECT_UNCONFIRMED : 0));
	}
	return unconfirmed ? -1 : 0;
}

void
mak4_inject_forget(pid_t pid)
{
	pthread_mutex_lock(&task_lock);
	for (size_t i = 0; i < ntasks; i++) {
		if (tasks[i].pid == pid) {
			mak4_inject_release_right(mach_task_self(),
			    tasks[i].task);
			tasks[i] = tasks[--ntasks];
			break;
		}
	}
	pthread_mutex_unlock(&task_lock);
}

static task_t
target_task(pid_t pid, char *err, size_t err_cap)
{
	task_t task = MACH_PORT_NULL;

	pthread_mutex_lock(&task_lock);
	for (size_t i = 0; i < ntasks; i++) {
		mach_port_type_t type = 0;
		if (tasks[i].pid != pid)
			continue;
		if (mach_port_type(mach_task_self(), tasks[i].task, &type) ==
		    KERN_SUCCESS && (type & MACH_PORT_TYPE_SEND)) {
			task = tasks[i].task;
			pthread_mutex_unlock(&task_lock);
			return task;
		}
		mak4_inject_release_right(mach_task_self(), tasks[i].task);
		tasks[i] = tasks[--ntasks];
		break;
	}
	if (check_kr(task_for_pid(mach_task_self(), pid, &task),
	    "task_for_pid (debugger permission and target security policy apply)",
	    err, err_cap) != 0) {
		pthread_mutex_unlock(&task_lock);
		return MACH_PORT_NULL;
	}
	if (ntasks == cap_tasks) {
		size_t next = cap_tasks ? cap_tasks * 2 : 16;
		struct task_entry *grown = realloc(tasks,
		    next * sizeof(*grown));
		if (grown) {
			tasks = grown;
			cap_tasks = next;
		}
	}
	if (ntasks < cap_tasks) {
		tasks[ntasks].pid = pid;
		tasks[ntasks].task = task;
		ntasks++;
	}
	pthread_mutex_unlock(&task_lock);
	return task;
}

static int
run_internal(pid_t pid, const char *path, const char *command,
    const char *argument, const char *token1, const char *token2,
    const char *entry, int existing_only, uint32_t offered, int *owned,
    task_t provided, char *reply, size_t reply_cap, char *err, size_t err_cap)
{
	task_t task;
	struct dyld_all_image_infos remote;
	int64_t delta;
	int rc;

	if (owned)
		*owned = 0;
	if (reply && reply_cap)
		reply[0] = '\0';
	if (err && err_cap)
		err[0] = '\0';
	if (pid <= 0 || pid == getpid()) {
		set_err(err, err_cap, "invalid target PID");
		return -1;
	}
	if (!path || path[0] != '/' || access(path, R_OK) != 0) {
		set_err(err, err_cap, "dylibs must be readable absolute paths");
		return -1;
	}
	if (provided) {
		pid_t actual = 0;
		task = provided;
		if (check_kr(pid_for_task(task, &actual),
		    "offered task identity", err, err_cap) != 0)
			return -1;
		if (actual != pid) {
			set_err(err, err_cap, "offered task identity changed");
			return -1;
		}
	} else {
		task = target_task(pid, err, err_cap);
		if (!task)
			return -1;
	}
	pthread_once(&local_once, init_local);
	if (!local_ok) {
		set_err(err, err_cap, "%s", local_err);
		if (!provided) mak4_inject_forget(pid);
		return -1;
	}
	if (read_images(task, &remote, err, err_cap) != 0) {
		if (!provided) mak4_inject_forget(pid);
		return -1;
	}
	if (!local_images.sharedCacheBaseAddress ||
	    !remote.sharedCacheBaseAddress ||
	    memcmp(local_images.sharedCacheUUID, remote.sharedCacheUUID, 16)) {
		set_err(err, err_cap,
		    "target shared cache differs; refusing local symbol addresses");
		if (!provided) mak4_inject_forget(pid);
		return -1;
	}
	delta = (int64_t)(remote.sharedCacheBaseAddress -
	    local_images.sharedCacheBaseAddress);
	rc = load_dylib(task, delta, path, command ? command : "",
	    argument ? argument : "", token1 ? token1 : "",
	    token2 ? token2 : "", entry ? entry : "", existing_only,
	    offered, owned, reply, reply_cap, err, err_cap);
	if (rc != 0 && !provided)
		mak4_inject_forget(pid);
	return rc;
}

int
mak4_inject_run(pid_t pid, const char *path, const char *command,
    const char *argument, const char *token1, const char *token2,
    const char *entry, int existing_only, char *reply, size_t reply_cap,
    char *err, size_t err_cap)
{
	return run_internal(pid, path, command, argument, token1, token2,
	    entry, existing_only, 0, NULL, MACH_PORT_NULL, reply, reply_cap,
	    err, err_cap);
}

int
mak4_inject_run_with_right(pid_t pid, const char *path,
    const char *command, const char *argument, const char *token,
    const char *entry, uint32_t task, uint32_t right, int *owned,
    char *reply, size_t reply_cap, char *err, size_t err_cap)
{
	if (owned)
		*owned = 0;
	if (!task || !right || !owned) {
		set_err(err, err_cap,
		    "offered right requires a task and ownership result");
		return -1;
	}
	return run_internal(pid, path, command, argument, token, "", entry,
	    0, right, owned, task, reply, reply_cap, err, err_cap);
}

#ifndef MAK4_INJECT_LIBRARY
static int
usage(void)
{
	fprintf(stderr,
	    "usage: mak4-inject PID DYLIB...\n"
	    "       mak4-inject --launch NAME OLDPID DYLIB...\n"
	    "       mak4-inject --call [--existing] PID DYLIB ENTRY COMMAND [ARG]\n");
	return 2;
}

static int
parse_pid(const char *s, pid_t *out)
{
	char *end = NULL;
	long pid;

	if (!s || *s < '0' || *s > '9')
		return -1;
	pid = strtol(s, &end, 10);
	if (*end || pid <= 0 || pid > INT32_MAX || pid == getpid())
		return -1;
	*out = (pid_t)pid;
	return 0;
}

int
main(int argc, char **argv)
{
	char err[512];

	if (argc < 3)
		return usage();
	if (!strcmp(argv[1], "--launch")) {
		const char *error = NULL;
		pid_t pid;
		int i;

		if (argc < 5)
			return usage();
		pid = mak4_launch_wait(argv[2], (pid_t)atoi(argv[3]),
		    10000, &error);
		if (pid < 0) {
			fprintf(stderr, "mak4-inject: %s\n", error);
			return 1;
		}
		for (i = 4; i < argc; ++i) {
			if (mak4_inject_run(pid, argv[i], "", "", "", "",
			    "mak4_buttons_call", 0, NULL, 0, err,
			    sizeof(err)) != 0) {
				fprintf(stderr, "mak4-inject: %s\n", err);
				return 1;
			}
		}
		printf("%d\n", pid);
		return 0;
	}
	if (!strcmp(argv[1], "--call")) {
		char reply[4096];
		const char *dylib, *entry, *command, *argument;
		pid_t pid;
		int idx = 2, existing = 0;

		if (idx < argc && !strcmp(argv[idx], "--existing")) {
			existing = 1;
			idx++;
		}
		if (argc - idx < 4 || argc - idx > 5)
			return usage();
		if (parse_pid(argv[idx], &pid) != 0) {
			fprintf(stderr, "mak4-inject: invalid target PID\n");
			return 2;
		}
		dylib = argv[idx + 1];
		entry = argv[idx + 2];
		command = argv[idx + 3];
		argument = argc - idx == 5 ? argv[idx + 4] : "";
		if (!*dylib || !*entry || !*command)
			return usage();
		if (mak4_inject_run(pid, dylib, command, argument, "", "",
		    entry, existing, reply, sizeof(reply), err,
		    sizeof(err)) != 0) {
			fprintf(stderr, "mak4-inject: %s\n", err);
			return 1;
		}
		if (reply[0])
			fputs(reply, stdout);
		return 0;
	}
	{
		pid_t pid;
		int i;

		if (parse_pid(argv[1], &pid) != 0) {
			fprintf(stderr, "mak4-inject: invalid target PID\n");
			return 2;
		}
		for (i = 2; i < argc; ++i) {
			if (mak4_inject_run(pid, argv[i], "", "", "", "",
			    "mak4_buttons_call", 0, NULL, 0, err,
			    sizeof(err)) != 0) {
				fprintf(stderr, "mak4-inject: %s\n", err);
				return 1;
			}
		}
		return 0;
	}
}
#endif
