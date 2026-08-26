#include "filter-chain.h"

int
mak4_filter_chain_emit(struct Mak4FilterChain *chain, uint64_t head,
    uint64_t node, int gaussian_first, int colour_led, int gaussian,
    float scale)
{
	if (node == head) {
		chain->head = head;
		chain->replaced = 0;
	}
	if (!head || scale != 1 || (!gaussian_first && !colour_led))
		return MAK4_FILTER_NATIVE;
	/* KWin's blur has no colour pass before the blur: a leading colour
	 * node goes when the Gaussian after it will be replaced. */
	if (!gaussian_first && node == head)
		return MAK4_FILTER_SKIP;
	if (gaussian) {
		chain->replaced = 0;
		return MAK4_FILTER_MARK;
	}
	return chain->head == head && chain->replaced ?
	    MAK4_FILTER_SKIP : MAK4_FILTER_NATIVE;
}

void
mak4_filter_chain_replaced(struct Mak4FilterChain *chain, uint64_t head)
{
	if (chain->head == head)
		chain->replaced = 1;
}
