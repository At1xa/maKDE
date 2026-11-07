#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "companion-trace.h"

void
mak4_companion_trace_add(struct mak4_companion_trace *trace,
    const char *format, ...)
{
	va_list args, copy;
	char *line;
	int length;

	if (trace->count == MAK4_COMPANION_TRACE_LIMIT)
		return;
	va_start(args, format);
	va_copy(copy, args);
	length = vsnprintf(NULL, 0, format, copy);
	va_end(copy);
	line = length < 0 ? NULL : malloc((size_t)length + 1);
	if (line) {
		vsnprintf(line, (size_t)length + 1, format, args);
		trace->lines[trace->count++] = line;
	}
	va_end(args);
}

void
mak4_companion_trace_clear(struct mak4_companion_trace *trace)
{
	while (trace->count) {
		--trace->count;
		free(trace->lines[trace->count]);
		trace->lines[trace->count] = NULL;
	}
}
