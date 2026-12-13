/* Fixed-capacity LRU helpers for array-backed caches.
 * Requires stddef.h, stdint.h and string.h. */

static inline void
mak4_lru_promote(void *base, size_t elem_size, size_t count, size_t idx,
                 void *tmp)
{
	char *p = (char *)base;

	if (idx + 1 >= count)
		return;
	memcpy(tmp, p + idx * elem_size, elem_size);
	memmove(p + idx * elem_size, p + (idx + 1) * elem_size,
	        (count - idx - 1) * elem_size);
	memcpy(p + (count - 1) * elem_size, tmp, elem_size);
}

static inline void
mak4_lru_shift(void *base, size_t elem_size, size_t count)
{
	char *p = (char *)base;

	if (count > 1)
		memmove(p, p + elem_size, (count - 1) * elem_size);
}
