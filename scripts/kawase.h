/*
 * Requires math.h, stddef.h and stdlib.h.
 *
 * KWin 6.8.2 dual Kawase blur (plugins/blur shaders, initBlurStrengthValues)
 * in double precision, and its pipeline in blur.cpp, shared by blur probes.
 */

struct kawase_image {
	int w, h;
	double *p;
};

struct kawase_strength {
	int iterations;
	double offset;
};

struct kawase_color_matrix {
	float m[20];
};

static inline int
kawase_clampi(int v, int lo, int hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

static inline int
kawase_maxi(int a, int b)
{
	return a > b ? a : b;
}

static inline double
kawase_clampd(double v, double lo, double hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

static inline struct kawase_image
kawase_image_new(int w, int h)
{
	struct kawase_image img;

	img.w = w;
	img.h = h;
	img.p = calloc((size_t)w * (size_t)h, sizeof(double));
	if (!img.p && w > 0 && h > 0)
		abort();
	return img;
}

static inline void
kawase_image_free(struct kawase_image *img)
{
	free(img->p);
	img->p = NULL;
	img->w = 0;
	img->h = 0;
}

static inline struct kawase_image
kawase_image_clone(const struct kawase_image *src)
{
	struct kawase_image out = kawase_image_new(src->w, src->h);
	size_t n = (size_t)src->w * (size_t)src->h;
	size_t i;

	for (i = 0; i < n; i++)
		out.p[i] = src->p[i];
	return out;
}

static inline double
kawase_image_at(const struct kawase_image *img, int x, int y)
{
	return img->p[(size_t)y * (size_t)img->w + (size_t)x];
}

/* Bilinear, clamped to edge; x and y in pixel units, centres at i + 0.5. */
static inline double
kawase_sample(const struct kawase_image *img, double x, double y)
{
	int fx0, fy0, x0, y0, x1, y1;
	double fx, fy;

	x -= 0.5;
	y -= 0.5;
	fx0 = (int)floor(x);
	fy0 = (int)floor(y);
	x0 = kawase_clampi(fx0, 0, img->w - 1);
	y0 = kawase_clampi(fy0, 0, img->h - 1);
	x1 = kawase_clampi(fx0 + 1, 0, img->w - 1);
	y1 = kawase_clampi(fy0 + 1, 0, img->h - 1);
	fx = x - fx0;
	fy = y - fy0;
	return kawase_image_at(img, x0, y0) * (1 - fx) * (1 - fy) +
	       kawase_image_at(img, x1, y0) * fx * (1 - fy) +
	       kawase_image_at(img, x0, y1) * (1 - fx) * fy +
	       kawase_image_at(img, x1, y1) * fx * fy;
}

static inline double
kawase_sample_down(const struct kawase_image *src, double sx, double sy,
                   double d)
{
	return (kawase_sample(src, sx, sy) * 4 +
	        kawase_sample(src, sx - d, sy - d) +
	        kawase_sample(src, sx + d, sy + d) +
	        kawase_sample(src, sx + d, sy - d) +
	        kawase_sample(src, sx - d, sy + d)) /
	       8;
}

static inline double
kawase_sample_up(const struct kawase_image *src, double sx, double sy,
                 double d)
{
	static const double taps[8][3] = { { -2, 0, 1 }, { -1, 1, 2 },
	                                   { 0, 2, 1 },  { 1, 1, 2 },
	                                   { 2, 0, 1 },  { 1, -1, 2 },
	                                   { 0, -2, 1 }, { -1, -1, 2 } };
	double s = 0;
	int k;

	for (k = 0; k < 8; k++)
		s += kawase_sample(src, sx + taps[k][0] * d,
		                   sy + taps[k][1] * d) *
		     taps[k][2];
	return s / 12;
}

static inline struct kawase_image
kawase_down(const struct kawase_image *img, double o)
{
	struct kawase_image out = kawase_image_new(img->w / 2, img->h / 2);
	double d = 0.5 * o;
	int x, y;

	for (y = 0; y < out.h; y++)
		for (x = 0; x < out.w; x++)
			out.p[(size_t)y * (size_t)out.w + (size_t)x] =
				kawase_sample_down(img, (x + 0.5) * 2,
				                   (y + 0.5) * 2, d);
	return out;
}

static inline struct kawase_image
kawase_up(const struct kawase_image *img, double o)
{
	struct kawase_image out = kawase_image_new(img->w * 2, img->h * 2);
	double d = 0.5 * o;
	int x, y;

	for (y = 0; y < out.h; y++)
		for (x = 0; x < out.w; x++)
			out.p[(size_t)y * (size_t)out.w + (size_t)x] =
				kawase_sample_up(img, (x + 0.5) / 2,
				                 (y + 0.5) / 2, d);
	return out;
}

static inline struct kawase_image
kawase_blur(const struct kawase_image *src, int iterations, double o)
{
	struct kawase_image cur = kawase_image_clone(src);
	struct kawase_image next;
	int i;

	for (i = 0; i < iterations; i++) {
		next = kawase_down(&cur, o);
		kawase_image_free(&cur);
		cur = next;
	}
	for (i = 0; i < iterations; i++) {
		next = kawase_up(&cur, o);
		kawase_image_free(&cur);
		cur = next;
	}
	return cur;
}

/* initBlurStrengthValues: 15 steps spread over four downsample levels. */
static inline struct kawase_strength
kawase_strength(int strength)
{
	static const double offsets[4][2] = {
		{ 1, 2 }, { 2, 3 }, { 2, 5 }, { 3, 8 }
	};
	struct kawase_strength table[15];
	double total = 0;
	int remaining = 15;
	int count = 0;
	int i, j;

	for (i = 0; i < 4; i++)
		total += offsets[i][1] - offsets[i][0];
	for (i = 0; i < 4; i++) {
		double a = offsets[i][0];
		double b = offsets[i][1];
		int n = (int)ceil((b - a) / total * 15);

		remaining -= n;
		if (remaining < 0)
			n += remaining;
		for (j = 1; j <= n && count < 15; j++) {
			table[count].iterations = i + 1;
			table[count].offset = a + (b - a) / n * j;
			count++;
		}
	}
	return table[strength - 1];
}

/* One KWin pass into a w x h target; uv spans source, halfpixel is src's. */
static inline struct kawase_image
kawase_pass(const struct kawase_image *src, int w, int h, double offset,
            int is_down)
{
	struct kawase_image out = kawase_image_new(w, h);
	double d = 0.5 * offset;
	int x, y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++) {
			double sx = (x + 0.5) * src->w / w;
			double sy = (y + 0.5) * src->h / h;

			out.p[(size_t)y * (size_t)w + (size_t)x] =
				is_down ? kawase_sample_down(src, sx, sy, d) :
					  kawase_sample_up(src, sx, sy, d);
		}
	return out;
}

/*
 * blur.cpp on a device-pixel background at the given scale: GL_LINEAR blit
 * to logical size, levels of qRound(size / 2^i) (at least one texel), then
 * the last upsample at device size.
 */
static inline struct kawase_image
kawase_kwin(const struct kawase_image *device, int scale, int strength)
{
	struct kawase_strength st = kawase_strength(strength);
	int lw = device->w / scale;
	int lh = device->h / scale;
	struct kawase_image levels[8];
	struct kawase_image cur, out;
	int x, y, i, j;

	levels[0] = kawase_image_new(lw, lh);
	for (y = 0; y < lh; y++)
		for (x = 0; x < lw; x++) {
			double s = 0;

			for (j = 0; j < scale; j++)
				for (i = 0; i < scale; i++)
					s += kawase_image_at(device,
					                     x * scale + i,
					                     y * scale + j);
			levels[0].p[(size_t)y * (size_t)lw + (size_t)x] =
				s / (scale * scale);
		}
	for (i = 1; i <= st.iterations; i++)
		levels[i] = kawase_pass(
			&levels[i - 1],
			kawase_maxi(1, (int)lround(lw / (double)(1 << i))),
			kawase_maxi(1, (int)lround(lh / (double)(1 << i))),
			st.offset, 1);
	cur = kawase_image_clone(&levels[st.iterations]);
	for (i = st.iterations; i > 1; i--) {
		struct kawase_image next = kawase_pass(
			&cur, levels[i - 1].w, levels[i - 1].h, st.offset, 0);

		kawase_image_free(&cur);
		cur = next;
	}
	out = kawase_pass(&cur, device->w, device->h, st.offset, 0);
	kawase_image_free(&cur);
	for (i = 0; i <= st.iterations; i++)
		kawase_image_free(&levels[i]);
	return out;
}

/* blur.cpp colorTransformMatrix(Saturation / 100, 1.0), row-major 4x5. */
static inline struct kawase_color_matrix
kawase_saturation_matrix(double saturation)
{
	static const double l[3] = { 0.2126, 0.7152, 0.0722 };
	struct kawase_color_matrix out = { { 0 } };
	int row, col;

	for (row = 0; row < 3; row++)
		for (col = 0; col < 3; col++)
			out.m[row * 5 + col] =
				(float)((1 - saturation) * l[col] +
				        (row == col ? saturation : 0));
	out.m[18] = 1;
	return out;
}
