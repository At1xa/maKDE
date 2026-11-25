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

struct task_entry { pid_t pid; task_t task; };

static pthread_mutex_t task_lock = PTHREAD_MUTEX_INITIALIZER;
static struct task_entry *tasks;
static size_t ntasks, cap_tasks;
static pthread_once_t local_once = PTHREAD_ONCE_INIT;
static struct dyld_all_image_infos local_images;
static int local_ok;
static char local_err[256];

static int
set_err(char *err, size_t cap, const char *fmt, ...)
{
	va_list ap;
	if (err && cap) {
		va_start(ap, fmt);
		vsnprintf(err, cap, fmt, ap);
		va_end(ap);
	}
	return -1;
}

static int
check_kr(kern_return_t kr, const char *op, char *err, size_t cap)
{
	return kr == KERN_SUCCESS ? 0 : set_err(err, cap, "%s: %s", op, mach_error_string(kr));
}

static int
read_remote(task_t task, mach_vm_address_t addr, void *out, size_t size, char *err, size_t cap)
{
	mach_vm_size_t actual = 0;
	kern_return_t kr = mach_vm_read_overwrite(task, addr, size, (mach_vm_address_t)out, &actual);
	if (kr != KERN_SUCCESS)
		return set_err(err, cap, "read target at %llu (%zu bytes): %s",
		    (unsigned long long)addr, size, mach_error_string(kr));
	return actual == size ? 0 : set_err(err, cap, "short target read");
}

static int
read_images(task_t task, struct dyld_all_image_infos *out, char *err, size_t cap)
{
	task_dyld_info_data_t info = { 0 };
	mach_msg_type_number_t count = TASK_DYLD_INFO_COUNT;
	size_t prefix = offsetof(struct dyld_all_image_infos, sharedCacheBaseAddress) + sizeof(uintptr_t);

	if (check_kr(task_info(task, TASK_DYLD_INFO, (task_info_t)&info, &count), "TASK_DYLD_INFO", err, cap) != 0)
		return -1;
	if (info.all_image_info_format != TASK_DYLD_ALL_IMAGE_INFO_64 || info.all_image_info_size < prefix)
		return set_err(err, cap, "unsupported target dyld information");
	memset(out, 0, sizeof(*out));
	if (read_remote(task, info.all_image_info_addr, out, prefix, err, cap) != 0)
		return -1;
	return out->version < 15 ? set_err(err, cap, "unsupported dyld version") : 0;
}

static void init_local(void) { local_ok = read_images(mach_task_self(), &local_images, local_err, sizeof(local_err)) == 0; }

static int
resolve_symbol(const char *name, int64_t delta, uint64_t *out, char *err, size_t cap)
{
	void *p = dlsym(RTLD_DEFAULT, name);
	if (!p)
		return set_err(err, cap, "missing symbol: %s", name);
	*out = (uint64_t)((int64_t)(uint64_t)ptrauth_strip(p, ptrauth_key_function_pointer) + delta);
	return 0;
}

static uint64_t
now_ns(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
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
	const size_t code_size = (size_t)(mak4_bootstrap_end - mak4_bootstrap), stack_size = 64 * 1024;
	const char *strs[6] = { path, command, argument, token1, token2, entry };
	size_t offs[6], data_size = sizeof(Request), pos = sizeof(Request), i;
	char *payload = NULL;
	Request req = { 0 };
	static const struct { const char *name; size_t off; } syms[] = {
		{ "pthread_create_from_mach_thread", offsetof(Request, create) },
		{ "dlopen", offsetof(Request, open) },
		{ "pthread_detach", offsetof(Request, detach) },
		{ "pthread_self", offsetof(Request, self) },
		{ "dlsym", offsetof(Request, lookup) },
		{ "dlclose", offsetof(Request, close) },
		{ "mach_thread_self", offsetof(Request, machThread) },
	};
	arm_thread_state64_t state = { 0 }, remote_state = { 0 };
	mach_msg_type_number_t state_count = ARM_THREAD_STATE64_COUNT, target_count = 0;
	thread_act_array_t target_threads = NULL;
	kern_return_t conv;
	uint64_t deadline, pause_us = 100;

	if (owned)
		*owned = 1;
	for (i = 0; i < 6; i++)
		data_size += strlen(strs[i]) + 1;
	if (!(payload = calloc(1, data_size))) {
		set_err(err, err_cap, "out of memory");
		goto cleanup;
	}
	for (i = 0; i < 6; i++) {
		size_t n = strlen(strs[i]) + 1;
		offs[i] = pos;
		memcpy(payload + pos, strs[i], n);
		pos += n;
	}
	if (check_kr(mach_vm_allocate(task, &code, code_size, VM_FLAGS_ANYWHERE), "allocate code", err, err_cap) ||
	    check_kr(mach_vm_allocate(task, &data, data_size, VM_FLAGS_ANYWHERE), "allocate request", err, err_cap) ||
	    check_kr(mach_vm_allocate(task, &stack, stack_size, VM_FLAGS_ANYWHERE), "allocate stack", err, err_cap) ||
	    check_kr(mach_vm_write(task, code, (vm_offset_t)mak4_bootstrap, (mach_msg_type_number_t)code_size), "write code", err, err_cap) ||
	    check_kr(mach_vm_protect(task, code, code_size, 0, VM_PROT_READ | VM_PROT_EXECUTE), "protect code RX", err, err_cap))
		goto cleanup;
	for (i = 0; i < sizeof(syms) / sizeof(syms[0]); i++)
		if (resolve_symbol(syms[i].name, delta, (uint64_t *)((char *)&req + syms[i].off), err, err_cap))
			goto cleanup;
	if (*token1 || *token2) {
		if (resolve_symbol("sandbox_extension_consume", delta, &req.consume, err, err_cap))
			goto cleanup;
		req.token1 = *token1 ? data + offs[3] : 0;
		req.token2 = *token2 ? data + offs[4] : 0;
	}
	req.worker = code + (uint64_t)(mak4_worker - mak4_bootstrap);
	req.path = data + offs[0];
	req.command = *command ? data + offs[1] : 0;
	req.argument = data + offs[2];
	req.entry = data + offs[5];
	req.mode = existing_only || !strcmp(command, "verify") || !strcmp(command, "restore") || !strcmp(command, "release");
	memcpy(payload, &req, sizeof(req));
	if (check_kr(mach_vm_write(task, data, (vm_offset_t)payload, (mach_msg_type_number_t)data_size), "write request", err, err_cap))
		goto cleanup;
	state.__x[0] = data;
	arm_thread_state64_set_sp(state, stack + stack_size - 16);
	arm_thread_state64_set_pc_fptr(state, ptrauth_sign_unauthenticated((void *)(uintptr_t)code, ptrauth_key_function_pointer, 0));
	if (check_kr(task_threads(task, &target_threads, &target_count), "target threads", err, err_cap))
		goto cleanup;
	conv = target_count ? thread_convert_thread_state(target_threads[0],
	    THREAD_CONVERT_THREAD_STATE_FROM_SELF, ARM_THREAD_STATE64,
	    (thread_state_t)&state, ARM_THREAD_STATE64_COUNT, (thread_state_t)&remote_state, &state_count) : KERN_FAILURE;
	for (mach_msg_type_number_t t = 0; t < target_count; ++t)
		mak4_inject_release_right(mach_task_self(), target_threads[t]);
	mach_vm_deallocate(mach_task_self(), (mach_vm_address_t)target_threads, target_count * sizeof(thread_t));
	if (check_kr(conv, "convert target thread state", err, err_cap) ||
	    check_kr(thread_create_running(task, ARM_THREAD_STATE64, (thread_state_t)&remote_state, state_count, &thread), "start bootstrap", err, err_cap))
		goto cleanup;

	launched = 1;
	deadline = now_ns() + 10000000000ULL;
	for (;;) {
		struct timespec ts;
		if (read_remote(task, data, &req, offsetof(Request, reply), err, err_cap))
			goto cleanup;
		if (req.started && req.error) {
			safe = 1;
			set_err(err, err_cap, "pthread creation failed: %u", req.error);
			goto cleanup;
		}
		if (req.done)
			break;
		if (now_ns() >= deadline) {
			set_err(err, err_cap, "load timed out before target worker completion");
			goto cleanup;
		}
		ts.tv_sec = 0;
		ts.tv_nsec = (long)(pause_us * 1000);
		nanosleep(&ts, NULL);
		pause_us = pause_us * 2 < 1000 ? pause_us * 2 : 1000;
	}
	if ((safe = mak4_inject_worker_exited(task, req.workerPort, 20)))
		mak4_inject_release_right(task, req.workerPort);
	if (req.workerError) {
		set_err(err, err_cap, "native worker failed at stage %u", req.workerError);
		goto cleanup;
	}
	if (!req.handle) {
		set_err(err, err_cap, "runtime unavailable: %s", path);
		goto cleanup;
	}
	if (read_remote(task, data + offsetof(Request, reply), req.reply, sizeof(req.reply), err, err_cap))
		goto cleanup;
	req.reply[sizeof(req.reply) - 1] = '\0';
	if (reply && reply_cap)
		snprintf(reply, reply_cap, "%s", req.reply);
	unconfirmed = 0;

cleanup:
	free(payload);
	{
		struct mak4_inject_memory mem = { task, thread, code, data, stack, code_size, data_size, stack_size, offered };
		mak4_inject_memory_dispose(&mem, (launched && !safe ? MAK4_INJECT_PENDING : 0) | (unconfirmed ? MAK4_INJECT_UNCONFIRMED : 0));
	}
	return unconfirmed ? -1 : 0;
}

void
mak4_inject_forget(pid_t pid)
{
	pthread_mutex_lock(&task_lock);
	for (size_t i = 0; i < ntasks; i++)
		if (tasks[i].pid == pid) {
			mak4_inject_release_right(mach_task_self(), tasks[i].task);
			tasks[i] = tasks[--ntasks];
			break;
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
		if (mach_port_type(mach_task_self(), tasks[i].task, &type) == KERN_SUCCESS && (type & MACH_PORT_TYPE_SEND) &&
		    mach_port_mod_refs(mach_task_self(), tasks[i].task, MACH_PORT_RIGHT_SEND, 1) == KERN_SUCCESS) {
			task = tasks[i].task;
			pthread_mutex_unlock(&task_lock);
			return task;
		}
		mak4_inject_release_right(mach_task_self(), tasks[i].task);
		tasks[i] = tasks[--ntasks];
		break;
	}
	if (check_kr(task_for_pid(mach_task_self(), pid, &task),
	    "task_for_pid (debugger permission and target security policy apply)", err, err_cap)) {
		pthread_mutex_unlock(&task_lock);
		return MACH_PORT_NULL;
	}
	if (ntasks == cap_tasks) {
		size_t next = cap_tasks ? cap_tasks * 2 : 16;
		struct task_entry *grown = realloc(tasks, next * sizeof(*grown));
		if (grown) {
			tasks = grown;
			cap_tasks = next;
		}
	}
	if (ntasks < cap_tasks &&
	    mach_port_mod_refs(mach_task_self(), task, MACH_PORT_RIGHT_SEND, 1) == KERN_SUCCESS)
		tasks[ntasks++] = (struct task_entry){ pid, task };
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
	int rc;

	if (owned) *owned = 0;
	if (reply && reply_cap) reply[0] = '\0';
	if (err && err_cap) err[0] = '\0';
	if (pid <= 0 || pid == getpid())
		return set_err(err, err_cap, "invalid target PID");
	if (!path || path[0] != '/' || access(path, R_OK) != 0)
		return set_err(err, err_cap, "dylibs must be readable absolute paths");
	if (provided) {
		pid_t actual = 0;
		task = provided;
		if (check_kr(pid_for_task(task, &actual), "offered task identity", err, err_cap))
			return -1;
		if (actual != pid)
			return set_err(err, err_cap, "offered task identity changed");
	} else if (!(task = target_task(pid, err, err_cap))) {
		return -1;
	}
	pthread_once(&local_once, init_local);
	if (!local_ok) {
		set_err(err, err_cap, "%s", local_err);
		rc = -1;
	} else if (read_images(task, &remote, err, err_cap) != 0) {
		rc = -1;
	} else if (!local_images.sharedCacheBaseAddress || !remote.sharedCacheBaseAddress ||
	    memcmp(local_images.sharedCacheUUID, remote.sharedCacheUUID, 16)) {
		rc = set_err(err, err_cap, "target shared cache differs; refusing local symbol addresses");
	} else {
		rc = load_dylib(task, (int64_t)(remote.sharedCacheBaseAddress - local_images.sharedCacheBaseAddress),
		    path, command ? command : "", argument ? argument : "", token1 ? token1 : "",
		    token2 ? token2 : "", entry ? entry : "", existing_only, offered, owned, reply, reply_cap, err, err_cap);
	}
	if (!provided) {
		if (rc != 0)
			mak4_inject_forget(pid);
		mak4_inject_release_right(mach_task_self(), task);
	}
	return rc;
}

int
mak4_inject_run(pid_t pid, const char *path, const char *command,
    const char *argument, const char *token1, const char *token2,
    const char *entry, int existing_only, char *reply, size_t reply_cap,
    char *err, size_t err_cap)
{
	return run_internal(pid, path, command, argument, token1, token2, entry,
	    existing_only, 0, NULL, MACH_PORT_NULL, reply, reply_cap, err, err_cap);
}

int
mak4_inject_run_with_right(pid_t pid, const char *path,
    const char *command, const char *argument, const char *token,
    const char *entry, uint32_t task, uint32_t right, int *owned,
    char *reply, size_t reply_cap, char *err, size_t err_cap)
{
	if (owned)
		*owned = 0;
	if (!task || !right || !owned)
		return set_err(err, err_cap, "offered right requires a task and ownership result");
	return run_internal(pid, path, command, argument, token, "", entry, 0, right, owned, task, reply, reply_cap, err, err_cap);
}

#ifndef MAK4_INJECT_LIBRARY
static int
usage(void)
{
	fputs("usage: mak4-inject PID DYLIB...\n"
	    "       mak4-inject --launch NAME OLDPID DYLIB...\n"
	    "       mak4-inject --call [--existing] PID DYLIB ENTRY COMMAND [ARG]\n", stderr);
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

static int
inject_all(pid_t pid, char **dylibs, int count)
{
	char err[512];
	for (int i = 0; i < count; ++i)
		if (mak4_inject_run(pid, dylibs[i], "", "", "", "", "mak4_buttons_call", 0, NULL, 0, err, sizeof(err)))
			return fprintf(stderr, "mak4-inject: %s\n", err), 1;
	return 0;
}

int
main(int argc, char **argv)
{
	char err[512], reply[4096];
	pid_t pid;

	if (argc < 3)
		return usage();
	if (!strcmp(argv[1], "--launch")) {
		const char *error = NULL;
		if (argc < 5)
			return usage();
		if ((pid = mak4_launch_wait(argv[2], (pid_t)atoi(argv[3]), 10000, &error)) < 0)
			return fprintf(stderr, "mak4-inject: %s\n", error), 1;
		if (inject_all(pid, argv + 4, argc - 4))
			return 1;
		printf("%d\n", pid);
		return 0;
	}
	if (!strcmp(argv[1], "--call")) {
		int idx = 2, existing = !!(argc > 2 && !strcmp(argv[2], "--existing"));
		const char *dylib, *entry, *command, *argument;
		idx += existing;
		if (argc - idx < 4 || argc - idx > 5)
			return usage();
		if (parse_pid(argv[idx], &pid))
			return fputs("mak4-inject: invalid target PID\n", stderr), 2;
		dylib = argv[idx + 1];
		entry = argv[idx + 2];
		command = argv[idx + 3];
		argument = argc - idx == 5 ? argv[idx + 4] : "";
		if (!*dylib || !*entry || !*command)
			return usage();
		if (mak4_inject_run(pid, dylib, command, argument, "", "", entry, existing, reply, sizeof(reply), err, sizeof(err)))
			return fprintf(stderr, "mak4-inject: %s\n", err), 1;
		if (reply[0])
			fputs(reply, stdout);
		return 0;
	}
	if (parse_pid(argv[1], &pid))
		return fputs("mak4-inject: invalid target PID\n", stderr), 2;
	return inject_all(pid, argv + 2, argc - 2);
}
#endif
