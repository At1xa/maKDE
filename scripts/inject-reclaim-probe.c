#include <errno.h>
#include <libproc.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/mig_errors.h>
#include <mach/notify.h>
#include <pthread.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../src/inject/request.h"

#define CHECK(x) do { if (!(x)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
        exit(1); } } while (0)

extern char **environ;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready = PTHREAD_COND_INITIALIZER;
static pthread_key_t key;
static mach_port_t worker;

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

static double
milliseconds(void)
{
	struct timespec now;

	CHECK(!clock_gettime(CLOCK_MONOTONIC, &now));
	return now.tv_sec * 1000.0 + now.tv_nsec / 1000000.0;
}

static void
slowexit(void *value)
{
	(void)value;
	usleep(1000000);
}

static void *
work(void *value)
{
	(void)value;
	CHECK(!pthread_setspecific(key, (void *)1));
	CHECK(!pthread_mutex_lock(&lock));
	worker = mach_thread_self();
	CHECK(!pthread_cond_signal(&ready));
	CHECK(!pthread_mutex_unlock(&lock));
	return NULL;
}

static int
dead(thread_t thread)
{
	thread_basic_info_data_t info;
	mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
	kern_return_t result;

	result = thread_info(thread, THREAD_BASIC_INFO, (thread_info_t)&info,
	    &count);
	if (result == KERN_INVALID_ARGUMENT || result == KERN_TERMINATED ||
	    result == MACH_SEND_INVALID_DEST || result == MACH_RCV_PORT_DIED ||
	    result == MIG_SERVER_DIED)
		return 1;
	CHECK(result == KERN_SUCCESS);
	return info.run_state == TH_STATE_HALTED;
}

static uint64_t
number(const char *text)
{
	unsigned long long value;
	char *end;

	CHECK(*text >= '0' && *text <= '9');
	errno = 0;
	value = strtoull(text, &end, 10);
	CHECK(*text && !*end && !errno && value);
	return value;
}

static int
reclaim(char **argv)
{
	task_t task;
	thread_t thread;
	mach_msg_type_name_t type;
	pid_t pid = (pid_t)number(argv[2]);
	uint64_t identity = number(argv[3]);
	mach_vm_address_t code = number(argv[4]), data = number(argv[6]);
	mach_vm_size_t codesize = number(argv[5]), datasize = number(argv[7]);
	mach_port_t remote = (mach_port_t)number(argv[8]);
	mach_port_t notification, previous;
	mach_port_t offered;
	mach_vm_size_t actual;
	union {
		mach_dead_name_notification_t note;
		char bytes[sizeof(mach_dead_name_notification_t) +
		    MAX_TRAILER_SIZE];
	} message;

	CHECK(pid == getppid());
	CHECK(birth(pid) == identity);
	CHECK(task_for_pid(mach_task_self(), pid, &task) == KERN_SUCCESS);
	CHECK(birth(pid) == identity);
	CHECK(mach_port_extract_right(task, remote, MACH_MSG_TYPE_COPY_SEND,
	    &thread, &type) == KERN_SUCCESS);
	CHECK(type == MACH_MSG_TYPE_PORT_SEND);
	CHECK(mach_port_deallocate(task, remote) == KERN_SUCCESS);
	CHECK(mach_vm_read_overwrite(task,
	    data + sizeof(struct mak4_inject_request), sizeof(offered),
	    (mach_vm_address_t)&offered, &actual) == KERN_SUCCESS &&
	    actual == sizeof(offered) && MACH_PORT_VALID(offered));
	CHECK(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	    &notification) == KERN_SUCCESS);
	CHECK(mach_port_request_notification(mach_task_self(), thread,
	    MACH_NOTIFY_DEAD_NAME, 0, notification,
	    MACH_MSG_TYPE_MAKE_SEND_ONCE, &previous) == KERN_SUCCESS);
	CHECK(previous == MACH_PORT_NULL);
	CHECK(mach_msg(&message.note.not_header,
	    MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof(message), notification,
	    5000, MACH_PORT_NULL) == MACH_MSG_SUCCESS);
	CHECK(message.note.not_header.msgh_id == MACH_NOTIFY_DEAD_NAME &&
	    message.note.not_port == thread && dead(thread));
	CHECK(mach_port_deallocate(mach_task_self(),
	    message.note.not_port) == KERN_SUCCESS);
	CHECK(mach_port_mod_refs(mach_task_self(), notification,
	    MACH_PORT_RIGHT_RECEIVE, -1) == KERN_SUCCESS);
	CHECK(mach_port_deallocate(task, offered) == KERN_SUCCESS);
	CHECK(mach_vm_deallocate(task, code, codesize) == KERN_SUCCESS);
	CHECK(mach_vm_deallocate(task, data, datasize) == KERN_SUCCESS);
	CHECK(mach_port_deallocate(mach_task_self(), thread) == KERN_SUCCESS);
	CHECK(mach_port_deallocate(mach_task_self(), task) == KERN_SUCCESS);
	return 0;
}

static int
mapped(mach_vm_address_t address)
{
	unsigned char byte;
	mach_vm_size_t actual = 0;
	kern_return_t result;

	result = mach_vm_read_overwrite(mach_task_self(), address, 1,
	    (mach_vm_address_t)&byte, &actual);
	CHECK(result == KERN_SUCCESS || result == KERN_INVALID_ADDRESS);
	return result == KERN_SUCCESS && actual == 1;
}

int
main(int argc, char **argv)
{
	mach_vm_address_t code = 0, data = 0;
	mach_vm_size_t size = 16384;
	struct mak4_inject_request *request;
	mach_port_t offered;
	mach_port_urefs_t references;
	pthread_t thread;
	char values[8][32], *arguments[10];
	uint64_t numbers[7];
	pid_t child;
	double started, elapsed;
	int status, result;
	unsigned i;
	int detached = argc == 3 && !strcmp(argv[1], "--detach-helper");
	int helper = detached || (argc == 3 && !strcmp(argv[1], "--helper"));

	if (argc == 9 && !strcmp(argv[1], "--reclaim"))
		return reclaim(argv);
	CHECK(argc == 1 || helper);
	CHECK(mach_vm_allocate(mach_task_self(), &code, size,
	    VM_FLAGS_ANYWHERE) == KERN_SUCCESS);
	CHECK(mach_vm_allocate(mach_task_self(), &data, size,
	    VM_FLAGS_ANYWHERE) == KERN_SUCCESS);
	CHECK(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	    &offered) == KERN_SUCCESS);
	CHECK(mach_port_insert_right(mach_task_self(), offered, offered,
	    MACH_MSG_TYPE_MAKE_SEND) == KERN_SUCCESS);
	CHECK(mach_port_mod_refs(mach_task_self(), offered,
	    MACH_PORT_RIGHT_SEND, 1) == KERN_SUCCESS);
	CHECK(!pthread_key_create(&key, slowexit));
	CHECK(!pthread_mutex_lock(&lock));
	CHECK(!pthread_create(&thread, NULL, work, NULL));
	while (!worker)
		CHECK(!pthread_cond_wait(&ready, &lock));
	CHECK(!pthread_mutex_unlock(&lock));
	CHECK(mach_port_mod_refs(mach_task_self(), worker,
	    MACH_PORT_RIGHT_SEND, 1) == KERN_SUCCESS);
	request = (struct mak4_inject_request *)(uintptr_t)data;
	request->workerPort = worker;
	request->started = request->done = 1;
	memcpy((char *)request + sizeof(*request), &offered, sizeof(offered));
	numbers[0] = getpid();
	numbers[1] = birth(getpid());
	numbers[2] = code;
	numbers[3] = size;
	numbers[4] = data;
	numbers[5] = size;
	numbers[6] = worker;
	arguments[0] = argv[0];
	arguments[1] = "--reclaim";
	for (i = 0; i < 7; i++) {
		snprintf(values[i], sizeof(values[i]), "%llu",
		    (unsigned long long)numbers[i]);
		arguments[i + 2] = values[i];
	}
	snprintf(values[7], sizeof(values[7]), "%u", offered);
	arguments[9] = NULL;
	if (helper) {
		arguments[0] = argv[2];
		arguments[1] = detached ? "--detach" : "--foreground";
		arguments[8] = values[7];
	}
	started = milliseconds();
	CHECK(!posix_spawn(&child, arguments[0], NULL, NULL,
	    arguments, environ));
	do {
		result = waitpid(child, &status, WNOHANG);
		CHECK(result >= 0 || errno == EINTR);
		if (!result && (!mapped(code) || !mapped(data)))
			CHECK(dead(worker));
		usleep(1000);
	} while (result != child);
	elapsed = milliseconds() - started;
	CHECK(WIFEXITED(status) && !WEXITSTATUS(status));
	if (detached) {
		CHECK(elapsed < 500 && !dead(worker));
		CHECK(mapped(code) && mapped(data));
		while (mapped(code) || mapped(data)) {
			CHECK(milliseconds() - started < 5000);
			usleep(1000);
		}
		elapsed = milliseconds() - started;
	}
	CHECK(elapsed >= 500 && elapsed < 5000);
	CHECK(dead(worker) && !mapped(code) && !mapped(data));
	CHECK(mach_port_get_refs(mach_task_self(), offered,
	    MACH_PORT_RIGHT_SEND, &references) == KERN_SUCCESS &&
	    references == 1);
	CHECK(mach_port_deallocate(mach_task_self(), offered) == KERN_SUCCESS);
	CHECK(mach_port_mod_refs(mach_task_self(), offered,
	    MACH_PORT_RIGHT_RECEIVE, -1) == KERN_SUCCESS);
	CHECK(!pthread_join(thread, NULL));
	CHECK(mach_port_deallocate(mach_task_self(), worker) == KERN_SUCCESS);
	CHECK(!pthread_key_delete(key));
	printf("PASS: independent process reclaimed both mappings and one "
	    "offered reference after "
	    "worker TLS exit (%.1f ms)\n", elapsed);
	return 0;
}
