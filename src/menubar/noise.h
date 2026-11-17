/* Requires stddef.h, stdint.h, string.h, sys/time.h.
 * KWin's BSD additive lagged-Fibonacci noise texture fill (pure C). */

static inline void
mkd_kwin_noise_fill(uint8_t *dst, size_t pixels, size_t stride, int strength)
{
	struct timeval tv;
	uint32_t x[34], v;
	int32_t wd;
	size_t i;

	if (!dst || !pixels || !stride || strength <= 0)
		return;
	gettimeofday(&tv, NULL);
	wd = (int32_t)(tv.tv_usec / 1000);
	x[0] = (uint32_t)(wd ? wd : (wd = 1));
	for (i = 1; i < 31; i++) {
		wd = 16807 * (wd % 127773) - 2836 * (wd / 127773);
		if (wd < 0)
			wd += 2147483647;
		x[i] = (uint32_t)wd;
	}
	for (; i < 34; i++)
		x[i] = x[i - 31];
	for (; i < 344 + pixels; i++) {
		v = x[(i - 31) % 34] + x[(i - 3) % 34];
		x[i % 34] = v;
		if (i >= 344) {
			uint8_t b = (uint8_t)((v >> 1) % (uint32_t)strength);
			if (stride == 1)
				dst[i - 344] = b;
			else
				memset(dst + (i - 344) * stride, b, stride);
		}
	}
}
