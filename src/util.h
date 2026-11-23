#include <stddef.h>

extern char *argv0;

struct vec {
	char **v;
	size_t n, cap;
};

void die(const char *fmt, ...)
    __attribute__((noreturn, format(printf, 1, 2)));
void *ecalloc(size_t n, size_t size);
void *emalloc(size_t size);
void *erealloc(void *p, size_t size);
char *copy_string(const char *text);
char *pathf(const char *fmt, ...)
    __attribute__((format(printf, 1, 2)));
char *read_text(const char *path);
/* Reads to EOF without closing fd. A partial read survives an error only when
 * partial is nonzero. Returned bytes are owned and terminated by a zero byte. */
char *read_descriptor(int fd, int partial);
char *mak4_read_line(const char *path, int number);
int mak4_write_text(const char *path, const char *text);
int mak4_env_on(const char *name);
int mak4_starts(const char *s, const char *prefix);
int mak4_name_cmp(const void *a, const void *b);
void vpush(struct vec *v, const char *s);
void vpush_owned(struct vec *v, char *s);
void vpushv(struct vec *v, int argc, char **argv);
void vpushf(struct vec *v, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
char **vargv(struct vec *v);
void vfree(struct vec *v);
/* mode zero preserves the source's creation mode and an existing target's. */
int mak4_copy_file(const char *src, const char *dst, unsigned mode);
/* Caller frees the kernel process snapshot. Exact names select the lowest PID,
 * confirming names longer than the kernel's command field through libproc. */
struct kinfo_proc *mak4_processes(size_t *count);
int mak4_process_named(const char *name);
/* A living process owned by the calling user; zero when none is found. */
int mak4_user_process_named(const char *name);
void mkdir_p(const char *path);
/* Never follows symlinks. strict reports failures; zero keeps cleanup best effort. */
void mak4_remove_tree(const char *path, int strict);
