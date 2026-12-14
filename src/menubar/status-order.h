/* Requires math.h, stddef.h and stdint.h. */
struct Mak4StatusOrder {
	double position;
	uint64_t sequence;
	size_t index;
	void *value;
};

static inline int
mak4_status_before(const struct Mak4StatusOrder *a,
                   const struct Mak4StatusOrder *b)
{
	double left = isnan(a->position) ? HUGE_VAL : a->position;
	double right = isnan(b->position) ? HUGE_VAL : b->position;

	if (left != right)
		return left < right;
	if (a->sequence != b->sequence)
		return a->sequence < b->sequence;
	return a->index < b->index;
}

static inline void
mak4_status_order(struct Mak4StatusOrder *items, size_t count)
{
	size_t i, j;

	for (i = 1; i < count; i++) {
		struct Mak4StatusOrder cur = items[i];

		for (j = i; j > 0 && mak4_status_before(&cur, &items[j - 1]);
		     j--)
			items[j] = items[j - 1];
		items[j] = cur;
	}
}
