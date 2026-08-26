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
/*
 * What to do with NODE of the backdrop chain starting at HEAD. GAUSSIAN_FIRST:
 * HEAD is the Gaussian. COLOUR_LED: HEAD is a colour node directly followed by
 * the Gaussian, and KWin's passes will fit the region. SCALE is the capture
 * scale.
 */
int mak4_filter_chain_emit(struct Mak4FilterChain *chain, uint64_t head,
    uint64_t node, int gaussian_first, int colour_led, int gaussian,
    float scale);
void mak4_filter_chain_replaced(struct Mak4FilterChain *chain, uint64_t head);
#ifdef __cplusplus
}
#endif
#endif
