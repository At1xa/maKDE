#include "helpers.h"
#include "../src/menubar/filter-chain.h"

int
main(void)
{
	struct Mak4FilterChain chain = {0};
	static const struct { int rep; uint64_t a, b; int c, d, e; float f; int want; } cases[] = {
		{0, 10, 10, 1, 0, 1, 1, MAK4_FILTER_MARK},
		{0, 10, 11, 1, 0, 0, 1, MAK4_FILTER_NATIVE},
		{0, 10, 10, 1, 0, 1, 1, MAK4_FILTER_MARK},
		{1, 10, 0, 0, 0, 0, 0, 0},
		{0, 10, 11, 1, 0, 0, 1, MAK4_FILTER_SKIP},
		{0, 10, 10, 1, 0, 1, 1, MAK4_FILTER_MARK},
		{0, 10, 11, 1, 0, 0, 1, MAK4_FILTER_NATIVE},
		{1, 99, 0, 0, 0, 0, 0, 0},
		{0, 10, 11, 1, 0, 0, 1, MAK4_FILTER_NATIVE},
		{0, 20, 20, 0, 0, 0, 1, MAK4_FILTER_NATIVE},
		{0, 20, 21, 0, 0, 1, 1, MAK4_FILTER_NATIVE},
		{0, 30, 30, 1, 0, 1, .5f, MAK4_FILTER_NATIVE},
		{0, 30, 31, 1, 0, 0, .5f, MAK4_FILTER_NATIVE},
		{0, 40, 40, 0, 1, 0, 1, MAK4_FILTER_SKIP},
		{0, 40, 41, 0, 1, 1, 1, MAK4_FILTER_MARK},
		{0, 40, 42, 0, 1, 0, 1, MAK4_FILTER_NATIVE},
		{1, 40, 0, 0, 0, 0, 0, 0},
		{0, 40, 42, 0, 1, 0, 1, MAK4_FILTER_SKIP},
		{0, 50, 50, 0, 0, 0, 1, MAK4_FILTER_NATIVE},
		{0, 50, 51, 0, 0, 1, 1, MAK4_FILTER_NATIVE},
		{0, 60, 60, 0, 1, 0, .125f, MAK4_FILTER_NATIVE},
	};
	size_t i;

	for (i = 0; i < TEST_LEN(cases); i++) {
		if (cases[i].rep)
			mak4_filter_chain_replaced(&chain, cases[i].a);
		else
			CHECK(mak4_filter_chain_emit(&chain, cases[i].a, cases[i].b,
			    cases[i].c, cases[i].d, cases[i].e, cases[i].f) == cases[i].want);
	}
	puts("PASS: colour nodes skip only after completed replacement, "
	    "or lead a Gaussian KWin replaces");
	return 0;
}
