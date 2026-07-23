#ifndef MAK4_FILTER_CHAIN_H
#define MAK4_FILTER_CHAIN_H

#include <stdint.h>

enum { MAK4_FILTER_NATIVE, MAK4_FILTER_MARK, MAK4_FILTER_SKIP };
struct Mak4FilterChain {
	uint64_t head;
	int replaced;
};

#ifdef __cplusplus
extern "C" {
#endif
int mak4_filter_chain_emit(struct Mak4FilterChain *chain, uint64_t head,
    uint64_t node, int gaussian_first, int gaussian, float scale);
void mak4_filter_chain_replaced(struct Mak4FilterChain *chain, uint64_t head);
#ifdef __cplusplus
}
#endif
#endif
