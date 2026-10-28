#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/mach_vm.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <unistd.h>

#include "../src/inject/reclaim.h"
#include "../src/inject/request.h"

#define CHECK(x) do { if (!(x)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
        exit(1); } } while (0)

static int failstop;

kern_return_t
mak4_probe_thread_terminate(thread_t thread)
{
	if (failstop) {
		failstop = 0;
		return KERN_FAILURE;
	}
	return thread_terminate(thread);
}

static void
bootstrap(struct mak4_inject_request *request, uint64_t deadline)
{
	mach_wait_until(deadline);
	request->error = 1;
	__atomic_store_n(&request->started, 1, __ATOMIC_RELEASE);
	for (;;)
		__asm__ volatile("wfe");
}

static int
mapped(mach_vm_address_t address)
{
	unsigned char byte;
	mach_vm_size_t size = 0;

	return mach_vm_read_overwrite(mach_task_self(), address, 1,
	    (mach_vm_address_t)&byte, &size) == KERN_SUCCESS && size == 1;
}

static void
run(int pending, int failure)
{
	struct mak4_inject_memory memory = {0};
	arm_thread_state64_t state = {0};
	thread_basic_info_data_t info;
	mach_msg_type_number_t count;
	mach_timebase_info_data_t timebase;
	mach_port_t offered, thread;
	mach_port_urefs_t refs;
	mach_vm_address_t code, data, stack;
	uint64_t start, delay, elapsed;
	int unconfirmed = pending & MAK4_INJECT_UNCONFIRMED;

	CHECK(mach_timebase_info(&timebase) == KERN_SUCCESS);
	delay = UINT64_C(1000000000) * timebase.denom / timebase.numer;
	memory.task = mach_task_self();
	memory.code_size = memory.data_size = 16384;
	memory.stack_size = 65536;
	CHECK(mach_vm_allocate(memory.task, &memory.code, memory.code_size,
	    VM_FLAGS_ANYWHERE) == KERN_SUCCESS);
	CHECK(mach_vm_allocate(memory.task, &memory.data, memory.data_size,
	    VM_FLAGS_ANYWHERE) == KERN_SUCCESS);
	CHECK(mach_vm_allocate(memory.task, &memory.stack, memory.stack_size,
	    VM_FLAGS_ANYWHERE) == KERN_SUCCESS);
	CHECK(mach_port_allocate(memory.task, MACH_PORT_RIGHT_RECEIVE,
	    &offered) == KERN_SUCCESS);
	CHECK(mach_port_insert_right(memory.task, offered, offered,
	    MACH_MSG_TYPE_MAKE_SEND) == KERN_SUCCESS);
	CHECK(mach_port_mod_refs(memory.task, offered, MACH_PORT_RIGHT_SEND,
	    1) == KERN_SUCCESS);
	memory.offered = offered;
	code = memory.code;
	data = memory.data;
	stack = memory.stack;
	if (failure) {
		struct mak4_inject_request *request =
		    (struct mak4_inject_request *)(uintptr_t)data;

		request->error = request->started = 1;
	}
	start = mach_absolute_time();
	state.__x[0] = data;
	state.__x[1] = start + delay;
	arm_thread_state64_set_sp(state, stack + memory.stack_size - 16);
	arm_thread_state64_set_pc_fptr(state, &bootstrap);
	CHECK(thread_create_running(memory.task, ARM_THREAD_STATE64,
	    (thread_state_t)&state, ARM_THREAD_STATE64_COUNT,
	    &thread) == KERN_SUCCESS);
	CHECK(mach_port_mod_refs(memory.task, thread, MACH_PORT_RIGHT_SEND,
	    1) == KERN_SUCCESS);
	memory.bootstrap = thread;
	failstop = failure;
	mak4_inject_memory_dispose(&memory, pending);
	CHECK(!failstop);
	elapsed = mach_absolute_time() - start;
	if (!unconfirmed)
		CHECK(elapsed < delay / 2);
	else if (!failure)
		CHECK(elapsed >= delay);
	if (!failure && !unconfirmed)
		CHECK(mapped(code) && mapped(data) && mapped(stack));
	while (mapped(code) || mapped(data) || mapped(stack)) {
		CHECK(mach_absolute_time() - start < delay * 5);
		usleep(1000);
	}
	if (!failure)
		CHECK(mach_absolute_time() - start >= delay);
	count = THREAD_BASIC_INFO_COUNT;
	CHECK(thread_info(thread, THREAD_BASIC_INFO, (thread_info_t)&info,
	    &count) != KERN_SUCCESS || info.run_state == TH_STATE_HALTED);
	CHECK(mach_port_get_refs(memory.task, offered, MACH_PORT_RIGHT_SEND,
	    &refs) == KERN_SUCCESS && refs == 1);
	CHECK(mach_port_deallocate(memory.task, offered) == KERN_SUCCESS);
	CHECK(mach_port_mod_refs(memory.task, offered,
	    MACH_PORT_RIGHT_RECEIVE, -1) == KERN_SUCCESS);
	mak4_inject_release_right(memory.task, thread);
	printf("PASS: pending=%d termination-failure=%d reclaimed stack, "
	    "mappings and offered reference after bootstrap completion\n",
	    pending, failure);
}

int
main(int argc, char **argv)
{
	CHECK(argc == 2);
	CHECK(!setenv("MAK4_RECLAIMER", argv[1], 1));
	run(1, 0);
	run(0, 0);
	run(0, 1);
	run(MAK4_INJECT_PENDING | MAK4_INJECT_UNCONFIRMED, 0);
	run(MAK4_INJECT_PENDING | MAK4_INJECT_UNCONFIRMED, 1);
	return 0;
}
