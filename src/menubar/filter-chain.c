#include "filter-chain.h"

int
mak4_filter_chain_emit(struct Mak4FilterChain *chain, uint64_t head,
    uint64_t node, int gaussian_first, int gaussian, float scale)
{
	if (node == head) {
		chain->head = head;
		chain->replaced = 0;
	}
	if (!head || !gaussian_first || scale != 1)
		return MAK4_FILTER_NATIVE;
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
