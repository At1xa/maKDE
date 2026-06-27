#include <stddef.h>

extern char *argv0;

void die(const char *fmt, ...);
void *ecalloc(size_t n, size_t size);
void *emalloc(size_t size);
void *erealloc(void *p, size_t size);
