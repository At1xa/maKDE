/* Requires util.h and pid_t. */
int file_exists(const char *path);
int dir_exists(const char *path);
void mkdir_p(const char *path);
void remove_tree(const char *path);
void chomp(char *s);
pid_t spawn_exec(char *const argv[], int out, int err);
int wait_status(pid_t pid);
int run_inherit(char *const argv[]);
int run_null(char *const argv[]);
int capture3(char *const argv[], int merge_err, int null_err, char **out);
int elevate_once(void);
int elevate_run(char *const argv[], int quiet_stdout);
/* Restarts Dock and Finder and reapplies their modules (mak4.c). */
int restart_dock_finder(void);
