/* Requires mach/mach.h, stddef.h, stdint.h and sys/types.h. */
#define MAK4_ROOT_TASK_MAGIC 0x4D345450u
struct mak4_task_req {
	uint32_t magic;
	int32_t pid;
};
struct mak4_task_rep {
	int32_t kr;
	uint32_t port;
};
int mak4_root_socket_path(char *out, size_t size);
kern_return_t mak4_task_for_pid_at(const char *sock_path, pid_t pid,
                                   task_t *out);
kern_return_t mak4_task_for_pid(pid_t pid, task_t *out);
