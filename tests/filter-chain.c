#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/filter-chain.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	struct Mak4FilterChain chain = {0};

	CHECK(mak4_filter_chain_emit(&chain, 10, 10, 1, 0, 1, 1) ==
	    MAK4_FILTER_MARK);
	CHECK(mak4_filter_chain_emit(&chain, 10, 11, 1, 0, 0, 1) ==
	    MAK4_FILTER_NATIVE);
	CHECK(mak4_filter_chain_emit(&chain, 10, 10, 1, 0, 1, 1) ==
	    MAK4_FILTER_MARK);
	mak4_filter_chain_replaced(&chain, 10);
	CHECK(mak4_filter_chain_emit(&chain, 10, 11, 1, 0, 0, 1) ==
	    MAK4_FILTER_SKIP);
	CHECK(mak4_filter_chain_emit(&chain, 10, 10, 1, 0, 1, 1) ==
	    MAK4_FILTER_MARK);
	CHECK(mak4_filter_chain_emit(&chain, 10, 11, 1, 0, 0, 1) ==
	    MAK4_FILTER_NATIVE);
	mak4_filter_chain_replaced(&chain, 99);
	CHECK(mak4_filter_chain_emit(&chain, 10, 11, 1, 0, 0, 1) ==
	    MAK4_FILTER_NATIVE);
	CHECK(mak4_filter_chain_emit(&chain, 20, 20, 0, 0, 0, 1) ==
	    MAK4_FILTER_NATIVE);
	CHECK(mak4_filter_chain_emit(&chain, 20, 21, 0, 0, 1, 1) ==
	    MAK4_FILTER_NATIVE);
	CHECK(mak4_filter_chain_emit(&chain, 30, 30, 1, 0, 1, .5f) ==
	    MAK4_FILTER_NATIVE);
	CHECK(mak4_filter_chain_emit(&chain, 30, 31, 1, 0, 0, .5f) ==
	    MAK4_FILTER_NATIVE);
	/* A colour node leading the Gaussian goes when KWin's passes fit. */
	CHECK(mak4_filter_chain_emit(&chain, 40, 40, 0, 1, 0, 1) ==
	    MAK4_FILTER_SKIP);
	CHECK(mak4_filter_chain_emit(&chain, 40, 41, 0, 1, 1, 1) ==
	    MAK4_FILTER_MARK);
	CHECK(mak4_filter_chain_emit(&chain, 40, 42, 0, 1, 0, 1) ==
	    MAK4_FILTER_NATIVE);
	mak4_filter_chain_replaced(&chain, 40);
	CHECK(mak4_filter_chain_emit(&chain, 40, 42, 0, 1, 0, 1) ==
	    MAK4_FILTER_SKIP);
	CHECK(mak4_filter_chain_emit(&chain, 50, 50, 0, 0, 0, 1) ==
	    MAK4_FILTER_NATIVE);
	CHECK(mak4_filter_chain_emit(&chain, 50, 51, 0, 0, 1, 1) ==
	    MAK4_FILTER_NATIVE);
	CHECK(mak4_filter_chain_emit(&chain, 60, 60, 0, 1, 0, .125f) ==
	    MAK4_FILTER_NATIVE);
	puts("PASS: colour nodes skip only after completed replacement, "
	    "or lead a Gaussian KWin replaces");
	return 0;
}
