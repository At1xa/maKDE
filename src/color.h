/* Shared sRGB hex color parsing, luminance and KWin/CA contrast matrix.
 * Requires stddef.h and string.h. */

static inline int
mkd_hex_digit(unsigned char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static inline int
mkd_parse_hex_rgba(const char *s, double out[4], int *has_alpha,
                   int allow_alpha)
{
	size_t n, i, st, ch;

	if (!s || !out || s[0] != '#')
		return 0;
	n = strlen(s + 1);
	if (n != 3 && n != 6 && (!allow_alpha || n != 8))
		return 0;
	st = n == 3 ? 1 : 2;
	ch = n == 3 ? 3 : n / 2;
	for (i = 0; i < ch; i++) {
		int hi = mkd_hex_digit((unsigned char)s[1 + i * st]);
		int lo = n == 3 ? hi :
		                  mkd_hex_digit((unsigned char)s[2 + i * 2]);
		if (hi < 0 || lo < 0)
			return 0;
		out[i] = (double)((hi << 4) | lo) / 255.0;
	}
	if (ch == 3)
		out[3] = 1.0;
	if (has_alpha)
		*has_alpha = ch == 4;
	return 1;
}

static inline double
mkd_srgb_luma(double r, double g, double b)
{
	return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

static inline void
mkd_contrast_matrix(double contrast, double intensity, double saturation,
                    float *m, size_t row_stride, size_t col_stride,
                    size_t tx_base, size_t tx_stride)
{
	static const double lm[3] = { 0.2126, 0.7152, 0.0722 };
	size_t r, k;

	for (r = 0; r < 3; r++) {
		m[tx_base + r * tx_stride] =
			(float)(intensity * (1.0 - contrast) * 0.5);
		for (k = 0; k < 3; k++)
			m[r * row_stride + k * col_stride] =
				(float)(intensity * contrast *
				        ((1.0 - saturation) * lm[k] +
				         (r == k ? saturation : 0.0)));
	}
}
