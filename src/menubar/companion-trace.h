#ifndef MAK4_COMPANION_TRACE_H
#define MAK4_COMPANION_TRACE_H

#define MAK4_COMPANION_TRACE_LIMIT 1024

struct mak4_companion_trace {
	char *lines[MAK4_COMPANION_TRACE_LIMIT];
	unsigned count;
};

#ifdef __cplusplus
extern "C" {
#endif

void mak4_companion_trace_add(struct mak4_companion_trace *trace,
    const char *format, ...) __attribute__((format(printf, 2, 3)));
void mak4_companion_trace_clear(struct mak4_companion_trace *trace);

#ifdef __cplusplus
}
#endif

#endif
