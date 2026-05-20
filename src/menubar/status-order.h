#ifndef MAK4_STATUS_ORDER_H
#define MAK4_STATUS_ORDER_H

/* Requires stddef.h and stdint.h. */

/*
 * position: distance from the bar's trailing edge (HUGE_VAL: none saved).
 * sequence: creation order; native window numbers grow over time.
 * index: the caller's order, the last tie-break. value: the caller's item.
 */
struct Mak4StatusOrder {
	double position;
	uint64_t sequence;
	size_t index;
	void *value;
};

#ifdef __cplusplus
extern "C" {
#endif
/*
 * Apple's status item order from the clock: saved positions nearest first,
 * then items without one, oldest first, as WindowServer adds each new item
 * at the far end.
 */
void mak4_status_order(struct Mak4StatusOrder *items, size_t count);
#ifdef __cplusplus
}
#endif
#endif
