/* Requires stddef.h, stdint.h and sys/types.h. */

extern char *argv0;

#define LEN(a) (sizeof(a) / sizeof(*(a)))

enum {
	MKD_FD_INHERIT = -1,
	MKD_FD_NULL = -2
};

struct vec {
	char **v;
	size_t n, cap;
};

struct mkd_sb {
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
char *mkd_read_line(const char *path, int number);
int mkd_read_all(int fd, void *buf, size_t len);
int mkd_write_all(int fd, const void *buf, size_t len);
int mkd_unix_connect(const char *path, int timeout_sec);
/* Runs argv via the mkd-root broker socket (ac < 0 counts NULL-terminated av).
 * Returns child exit status (>= 0), -1 on socket/IO error, -2 on overflow. */
int mkd_root_exec(const char *sock, int ac, char *const av[], int quiet);
int mkd_write_text(const char *path, const char *text);
int mkd_write_atomic(const char *path, const void *buf, size_t len,
                      unsigned mode);
int mkd_env_on(const char *name);
int mkd_is_live(const char *state);
void mkd_env_filter(struct vec *out, const char *const *drop_prefixes,
                    size_t n);
static inline int
mkd_parse_toggle(const char *s, int *out)
{
	if (!s || (s[0] != '0' && s[0] != '1') || s[1] != '\0')
		return 0;
	if (out)
		*out = s[0] - '0';
	return 1;
}
int mkd_parse_int_range(const char *s, long lo, long hi, long *out);
int mkd_parse_double_range(const char *s, double lo, double hi, int gt_lo,
                           double *out);
int mkd_starts(const char *s, const char *prefix);
int mkd_ends(const char *s, const char *suffix, int nocase);
int mkd_has_word(const char *list, const char *word);
int mkd_name_cmp(const void *a, const void *b);
void mkd_chomp(char *s);
size_t mkd_trim_span(const char *s, size_t len, const char **out);
void mkd_strip_slashes(char *s);
int mkd_parent_dir(char *path);
const char *mkd_tmpdir(char *buf, size_t cap);
void vpush(struct vec *v, const char *s);
void vpush_owned(struct vec *v, char *s);
void vpushv(struct vec *v, int argc, char **argv);
void vpushf(struct vec *v, const char *fmt, ...)
	__attribute__((format(printf, 2, 3)));
void mkd_vpushm(struct vec *v, ...) __attribute__((sentinel));
int mkd_vec_has(const struct vec *v, const char *s);
void mkd_vec_add_unique(struct vec *v, const char *s);
char **vargv(struct vec *v);
void vfree(struct vec *v);
void mkd_sb_add(struct mkd_sb *b, const void *buf, size_t n);
void mkd_sb_adds(struct mkd_sb *b, const char *s);
void mkd_sb_addc(struct mkd_sb *b, char c);
void mkd_sb_addf(struct mkd_sb *b, const char *fmt, ...)
	__attribute__((format(printf, 2, 3)));
void mkd_sb_free(struct mkd_sb *b);
int mkd_stat_is(const char *path, mode_t mask);
int mkd_file_exists(const char *path);
int mkd_dir_exists(const char *path);
/* mode zero preserves the source's creation mode and an existing target's. */
int mkd_copy_file(const char *src, const char *dst, unsigned mode);
int mkd_copy_atomic(const char *src, const char *dst, unsigned mode,
                    int use_clone);
int mkd_copy_tree(const char *src, const char *dst, int overwrite);
int mkd_list_entries(const char *dir, struct vec *out, int dirs_only);
char *mkd_mktemp(const char *dir, const char *prefix, int is_dir);
/* Caller frees the kernel process snapshot. Exact names select the lowest PID,
 * confirming names longer than the kernel's command field through libproc. */
struct kinfo_proc *mkd_processes(size_t *count);
int mkd_find_proc_in(const struct kinfo_proc *list, size_t n, const char *name,
                     int flags, pid_t excl);
int mkd_process_named(const char *name);
/* A living process owned by the calling user; zero when none is found. */
int mkd_user_process_named(const char *name);
int mkd_proc_path(pid_t pid, char *buf, size_t cap);
pid_t mkd_exe_pid_in(const struct kinfo_proc *list, size_t n,
                     const char *path);
pid_t mkd_exe_pid(const char *path);
int mkd_root_socket(char *buf, size_t cap);
uint64_t mkd_now_ms(void);
pid_t mkd_spawn_env(char *const argv[], char *const envp[], int in_fd,
                     int out_fd, int err_fd, const char *chdir_to);
pid_t mkd_spawn(char *const argv[], int out_fd, int err_fd,
                 const char *chdir_to);
/* When maxrss is non-NULL, receives ru_maxrss (bytes on macOS). */
int mkd_wait(pid_t pid, long *maxrss);
int mkd_run(char *const argv[], int out_fd, int err_fd);
int mkd_capture(char *const argv[], int merge_err, int null_err, char **out);
int mkd_exit_wait(pid_t pid, int timeout_ms);
void mkd_wait_file(const char *path, int timeout_ms);
pid_t mkd_wait_proc_launch(const char *name, pid_t exclude_pid, int timeout_ms,
                           pid_t (*find_fn)(const char *, void *), void *ctx);
int mkd_mkdir_p(const char *path);
void mkdir_p(const char *path);
/* Never follows symlinks. strict reports failures; zero keeps cleanup best
 * effort. */
void mkd_remove_tree(const char *path, int strict);
