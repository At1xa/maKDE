/* Requires stddef.h, stdint.h and sys/types.h. */

extern char *argv0;

#define LEN(a) (sizeof(a) / sizeof(*(a)))

enum {
	MAK4_FD_INHERIT = -1,
	MAK4_FD_NULL = -2
};

struct vec {
	char **v;
	size_t n, cap;
};

struct mak4_sb {
	char *data;
	size_t len, cap;
};

void die(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
void *ecalloc(size_t n, size_t size);
void *emalloc(size_t size);
void *erealloc(void *p, size_t size);
char *copy_string(const char *text);
char *pathf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
char *read_text(const char *path);
/* Reads to EOF without closing fd. A partial read survives an error only when
 * partial is nonzero. Returned bytes are owned and terminated by a zero byte.
 */
char *read_descriptor(int fd, int partial);
char *mak4_read_line(const char *path, int number);
int mak4_write_all(int fd, const void *buf, size_t len);
int mak4_write_text(const char *path, const char *text);
int mak4_write_atomic(const char *path, const void *buf, size_t len,
                      unsigned mode);
int mak4_env_on(const char *name);
static inline int
mak4_parse_toggle(const char *s, int *out)
{
	if (!s || (s[0] != '0' && s[0] != '1') || s[1] != '\0')
		return 0;
	if (out)
		*out = s[0] - '0';
	return 1;
}
int mak4_starts(const char *s, const char *prefix);
int mak4_ends(const char *s, const char *suffix, int nocase);
int mak4_name_cmp(const void *a, const void *b);
void mak4_chomp(char *s);
size_t mak4_trim_span(const char *s, size_t len, const char **out);
void mak4_strip_slashes(char *s);
int mak4_parent_dir(char *path);
const char *mak4_tmpdir(char *buf, size_t cap);
void vpush(struct vec *v, const char *s);
void vpush_owned(struct vec *v, char *s);
void vpushv(struct vec *v, int argc, char **argv);
void vpushf(struct vec *v, const char *fmt, ...)
	__attribute__((format(printf, 2, 3)));
void mak4_vpushm(struct vec *v, ...) __attribute__((sentinel));
int mak4_vec_has(const struct vec *v, const char *s);
void mak4_vec_add_unique(struct vec *v, const char *s);
char **vargv(struct vec *v);
void vfree(struct vec *v);
void mak4_sb_add(struct mak4_sb *b, const void *buf, size_t n);
void mak4_sb_adds(struct mak4_sb *b, const char *s);
void mak4_sb_addc(struct mak4_sb *b, char c);
void mak4_sb_addf(struct mak4_sb *b, const char *fmt, ...)
	__attribute__((format(printf, 2, 3)));
void mak4_sb_free(struct mak4_sb *b);
int mak4_stat_is(const char *path, mode_t mask);
int mak4_file_exists(const char *path);
int mak4_dir_exists(const char *path);
/* mode zero preserves the source's creation mode and an existing target's. */
int mak4_copy_file(const char *src, const char *dst, unsigned mode);
int mak4_copy_tree(const char *src, const char *dst, int overwrite);
int mak4_list_entries(const char *dir, struct vec *out, int dirs_only);
char *mak4_mktemp(const char *dir, const char *prefix, int is_dir);
/* Caller frees the kernel process snapshot. Exact names select the lowest PID,
 * confirming names longer than the kernel's command field through libproc. */
struct kinfo_proc *mak4_processes(size_t *count);
int mak4_process_named(const char *name);
/* A living process owned by the calling user; zero when none is found. */
int mak4_user_process_named(const char *name);
int mak4_proc_path(pid_t pid, char *buf, size_t cap);
pid_t mak4_exe_pid(const char *path);
int mak4_root_socket(char *buf, size_t cap);
uint64_t mak4_now_ms(void);
pid_t mak4_spawn_env(char *const argv[], char *const envp[], int in_fd,
                     int out_fd, int err_fd, const char *chdir_to);
pid_t mak4_spawn(char *const argv[], int out_fd, int err_fd,
                 const char *chdir_to);
/* When maxrss is non-NULL, receives ru_maxrss (bytes on macOS). */
int mak4_wait(pid_t pid, long *maxrss);
int mak4_run(char *const argv[], int out_fd, int err_fd);
int mak4_capture(char *const argv[], int merge_err, int null_err, char **out);
int mak4_exit_wait(pid_t pid, int timeout_ms);
pid_t mak4_wait_proc_launch(const char *name, pid_t exclude_pid,
                            int timeout_ms,
                            pid_t (*find_fn)(const char *, void *), void *ctx);
int mak4_mkdir_p(const char *path);
void mkdir_p(const char *path);
/* Never follows symlinks. strict reports failures; zero keeps cleanup best
 * effort. */
void mak4_remove_tree(const char *path, int strict);
