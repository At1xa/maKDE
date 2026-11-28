/* Optional oracle from hash-verified native bytes; no Apple code committed. */
#include "helpers.h"
#include <math.h>
#include <stdint.h>
#include "../src/menubar/reveal-state.h"

extern double originalTravel(double, double, double, float, int);

static int check_case(double amount, double height, double companion, float maximum, int stationary, unsigned long *checked) {
	double actual = mak4_reveal_travel(amount, height, companion, maximum, stationary);
	double expected = originalTravel(amount, height, companion, maximum, stationary);
	(*checked)++;
	if (!memcmp(&actual, &expected, sizeof(actual))) return 1;
	printf("FAIL amount=%a height=%a companion=%a maximum=%a stationary=%d expected=%a actual=%a\n",
	    amount, height, companion, (double)maximum, stationary, expected, actual);
	return 0;
}

static uint64_t next_u64(uint64_t *state) {
	uint64_t z = (*state += 0x9e3779b97f4a7c15ULL);
	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
	z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
	return z ^ (z >> 31);
}

static double next_range(uint64_t *state, double lo, double hi) {
	return lo + (double)(next_u64(state) >> 11) * 0x1.0p-53 * (hi - lo);
}

int main(void) {
	const double amounts[] = {-INFINITY, -1.0, -0.0, 0.0, 0.01, 0.25, 0.5, 0.75, 0.99, 1.0, 2.0, INFINITY, NAN};
	const double heights[] = {0.0, 24.0, 32.0, 48.0, 49.0, 64.0, 100.0};
	const double companions[] = {-0.0, 0.0, 1.0, 4.5, 24.0, 64.0, NAN, INFINITY, -INFINITY};
	const float maxima[] = {-0.0f, 0.0f, 1.0f, 4.5f, 24.0f, 64.0f, (float)NAN, (float)INFINITY, -(float)INFINITY};
	uint64_t rng = 0x185cf95b0ULL;
	unsigned long checked = 0;

	for (size_t ia = 0; ia < TEST_LEN(amounts); ia++)
	for (size_t ih = 0; ih < TEST_LEN(heights); ih++)
	for (size_t ic = 0; ic < TEST_LEN(companions); ic++)
	for (size_t im = 0; im < TEST_LEN(maxima); im++)
	for (int s = 0; s <= 1; s++)
		if (!check_case(amounts[ia], heights[ih], companions[ic], maxima[im], s, &checked)) return 1;
	for (unsigned i = 0; i < 1000000; i++)
		if (!check_case(next_range(&rng, -0.1, 1.1), next_range(&rng, 1.0, 200.0),
		    next_range(&rng, 0.0, 200.0), (float)next_range(&rng, 0.0, 200.0), i % 7 == 0, &checked))
			return 1;
	for (unsigned i = 0; i < 1000000; i++) {
		uint64_t ab = next_u64(&rng), hb = next_u64(&rng), cb = next_u64(&rng);
		uint32_t mb = (uint32_t)next_u64(&rng);
		double a, h, c; float m;
		memcpy(&a, &ab, sizeof(a)); memcpy(&h, &hb, sizeof(h)); memcpy(&c, &cb, sizeof(c)); memcpy(&m, &mb, sizeof(m));
		if (!check_case(a, h, c, m, i % 7 == 0, &checked)) return 1;
	}
	printf("PASS: %lu native-instruction differential cases; all output bits match\n", checked);
	return 0;
}
