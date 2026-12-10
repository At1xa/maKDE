/* Requires math.h, stddef.h and stdint.h. */
struct Mak4StatusOrder {
	double position;
	uint64_t sequence;
	size_t index;
	void *value;
};

static inline void
mak4_status_order(struct Mak4StatusOrder *items, size_t count)
{
	size_t i, j;

	for (i = 1; i < count; i++) {
		struct Mak4StatusOrder cur = items[i];
		double cp = isnan(cur.position) ? HUGE_VAL : cur.position;

		for (j = i; j > 0; j--) {
			const struct Mak4StatusOrder *a = &items[j - 1];
			double ap =
				isnan(a->position) ? HUGE_VAL : a->position;

			if (ap < cp ||
			    (ap == cp && (a->sequence < cur.sequence ||
			                  (a->sequence == cur.sequence &&
			                   a->index <= cur.index))))
				break;
			items[j] = items[j - 1];
		}
		items[j] = cur;
	}
}
