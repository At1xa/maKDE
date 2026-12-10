/* Requires util.h and pid_t. Compatibility shims for theme.c + callbacks. */

static inline int
file_exists(const char *path)
{
	return mak4_file_exists(path);
}

static inline int
dir_exists(const char *path)
{
	return mak4_dir_exists(path);
}

static inline void
remove_tree(const char *path)
{
	mak4_remove_tree(path, 0);
}

static inline pid_t
spawn_exec(char *const argv[], int out, int err)
{
	return mak4_spawn(argv, out, err, NULL);
}

static inline int
wait_status(pid_t pid)
{
	int rc = mak4_wait(pid, NULL);

	return rc < 0 ? 1 : rc;
}

static inline int
run_inherit(char *const argv[])
{
	return mak4_run(argv, MAK4_FD_INHERIT, MAK4_FD_INHERIT);
}

static inline int
run_null(char *const argv[])
{
	return mak4_run(argv, MAK4_FD_NULL, MAK4_FD_NULL);
}

static inline int
capture3(char *const argv[], int merge_err, int null_err, char **out)
{
	return mak4_capture(argv, merge_err, null_err, out);
}

int elevate_once(void);
int elevate_run(char *const argv[], int quiet_stdout);
int restart_dock_finder(void);
