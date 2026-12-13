/* Fixed-capacity LRU helpers for array-backed caches.
 * Requires stddef.h, stdint.h and string.h. */

static inline uint64_t
mak4_lru_bump(uint64_t *clock)
{
	if (!++(*clock))
		*clock = 1;
	return *clock;
}

static inline uint64_t
mak4_lru_touch(uint64_t *stamps, size_t idx, uint64_t *clock)
{
	return stamps[idx] = mak4_lru_bump(clock);
}

static inline size_t
mak4_lru_pick(const uint64_t *stamps, size_t cap)
{
	size_t i, best = 0;

	for (i = 0; i < cap; i++) {
		if (!stamps[i])
			return i;
		if (stamps[i] < stamps[best])
			best = i;
	}
	return best;
}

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
