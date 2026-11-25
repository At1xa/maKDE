/* Optional oracle from hash-verified native bytes; no Apple code committed. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/menubar/reveal-state.h"

extern double originalTravel(double, double, double, float, int);

static int
check_case(double amount, double height, double companion, float maximum,
           int stationary, unsigned long *checked)
{
	double actual = mak4_reveal_travel(amount, height, companion, maximum,
	                                   stationary);
	double expected =
		originalTravel(amount, height, companion, maximum, stationary);

	(*checked)++;
	if (!memcmp(&actual, &expected, sizeof(actual)))
		return 1;
	printf("FAIL amount=%a height=%a companion=%a maximum=%a "
	       "stationary=%d "
	       "expected=%a actual=%a\n",
	       amount, height, companion, (double)maximum, stationary,
	       expected, actual);
	return 0;
}

static uint64_t
next_u64(uint64_t *state)
{
	uint64_t z;

	*state += 0x9e3779b97f4a7c15ULL;
	z = *state;
	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
	z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
	return z ^ (z >> 31);
}

static double
next_range(uint64_t *state, double lo, double hi)
{
	double unit = (double)(next_u64(state) >> 11) * 0x1.0p-53;

	return lo + unit * (hi - lo);
}

int
main(void)
{
	const double nan_val = NAN;
	const double inf_val = INFINITY;
	const double amounts[] = { -inf_val, -1.0,    -0.0,   0.0,  0.01,
	                           0.25,     0.5,     0.75,   0.99, 1.0,
	                           2.0,      inf_val, nan_val };
	const double heights[] = { 0.0, 24.0, 32.0, 48.0, 49.0, 64.0, 100.0 };
	const double companions[] = { -0.0, 0.0,     1.0,     4.5,     24.0,
	                              64.0, nan_val, inf_val, -inf_val };
	const float maxima[] = {
		-0.0f, 0.0f,           1.0f,           4.5f,           24.0f,
		64.0f, (float)nan_val, (float)inf_val, -(float)inf_val
	};
	uint64_t rng = 0x185cf95b0ULL;
	unsigned long checked = 0;
	size_t ia, ih, ic, im;
	int s;
	unsigned i;

	for (ia = 0; ia < sizeof(amounts) / sizeof(amounts[0]); ia++)
		for (ih = 0; ih < sizeof(heights) / sizeof(heights[0]); ih++)
			for (ic = 0;
			     ic < sizeof(companions) / sizeof(companions[0]);
			     ic++)
				for (im = 0;
				     im < sizeof(maxima) / sizeof(maxima[0]);
				     im++)
					for (s = 0; s <= 1; s++)
						if (!check_case(amounts[ia],
						                heights[ih],
						                companions[ic],
						                maxima[im], s,
						                &checked))
							return 1;

	for (i = 0; i < 1000000; i++) {
		double a = next_range(&rng, -0.1, 1.1);
		double h = next_range(&rng, 1.0, 200.0);
		double c = next_range(&rng, 0.0, 200.0);
		float m = (float)next_range(&rng, 0.0, 200.0);

		if (!check_case(a, h, c, m, i % 7 == 0, &checked))
			return 1;
	}

	for (i = 0; i < 1000000; i++) {
		uint64_t ab = next_u64(&rng);
		uint64_t hb = next_u64(&rng);
		uint64_t cb = next_u64(&rng);
		uint32_t mb = (uint32_t)next_u64(&rng);
		double a, h, c;
		float m;

		memcpy(&a, &ab, sizeof(a));
		memcpy(&h, &hb, sizeof(h));
		memcpy(&c, &cb, sizeof(c));
		memcpy(&m, &mb, sizeof(m));
		if (!check_case(a, h, c, m, i % 7 == 0, &checked))
			return 1;
	}

	printf("PASS: %lu native-instruction differential cases; "
	       "all output bits match\n",
	       checked);
	return 0;
}
