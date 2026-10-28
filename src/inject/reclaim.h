/* Requires mach/mach.h, mach/mach_vm.h, stdint.h and sys/types.h. */
#ifndef MAK4_INJECT_RECLAIM_H
#define MAK4_INJECT_RECLAIM_H

struct mak4_inject_memory {
	task_t task;
	thread_t bootstrap;
	mach_vm_address_t code, data, stack;
	mach_vm_size_t code_size, data_size, stack_size;
	mach_port_t offered;
};

enum {
	MAK4_INJECT_PENDING = 1,
	MAK4_INJECT_UNCONFIRMED = 2
};

#ifdef __cplusplus
extern "C" {
#endif

void mak4_inject_release_right(task_t task, mach_port_t port);
int mak4_inject_worker_exited(task_t task, mach_port_t worker,
    unsigned timeout);
void mak4_inject_memory_dispose(struct mak4_inject_memory *memory,
    int disposition);
int mak4_inject_reclaim(pid_t pid, uint64_t birth, mach_vm_address_t code,
    mach_vm_size_t code_size, mach_vm_address_t data,
    mach_vm_size_t data_size, mach_port_t offered, uint64_t bootstrap,
    mach_vm_address_t stack, mach_vm_size_t stack_size);

#ifdef __cplusplus
}
#endif
#endif
