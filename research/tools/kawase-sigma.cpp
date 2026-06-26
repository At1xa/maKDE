// KWin 6.4.6 dual Kawase blur (plugins/blur shaders, initBlurStrengthValues) on an
// impulse: the equivalent Gaussian sigma in pixels for each BlurStrength, which feeds
// blurSigma in src/menubar/panel-background.hpp. It also compares the blur with that
// Gaussian across a black-to-white edge, in 8-bit levels: Core Animation's backdrop
// blur is Gaussian, so the edge shows how far the shapes differ at equal width.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

struct Image {
	int w, h;
	std::vector<double> p;
	Image(int w, int h) : w(w), h(h), p((size_t)w * h) {}
	double at(int x, int y) const { return p[(size_t)y * w + x]; }
};

// Bilinear, clamped to the edge; x and y in pixel units, centres at i + 0.5.
static double sample(const Image &img, double x, double y)
{
	x -= 0.5;
	y -= 0.5;
	int x0 = std::clamp((int)std::floor(x), 0, img.w - 1), y0 = std::clamp((int)std::floor(y), 0, img.h - 1);
	int x1 = std::clamp(x0 + 1, 0, img.w - 1), y1 = std::clamp(y0 + 1, 0, img.h - 1);
	double fx = std::clamp(x - std::floor(x), 0.0, 1.0), fy = std::clamp(y - std::floor(y), 0.0, 1.0);
	return img.at(x0, y0) * (1 - fx) * (1 - fy) + img.at(x1, y0) * fx * (1 - fy) +
	    img.at(x0, y1) * (1 - fx) * fy + img.at(x1, y1) * fx * fy;
}

static Image down(const Image &img, double o)
{
	Image out(img.w / 2, img.h / 2);
	double d = 0.5 * o;
	for (int y = 0; y < out.h; y++)
		for (int x = 0; x < out.w; x++) {
			double sx = (x + 0.5) * 2, sy = (y + 0.5) * 2;
			double s = sample(img, sx, sy) * 4 + sample(img, sx - d, sy - d) + sample(img, sx + d, sy + d) +
			    sample(img, sx + d, sy - d) + sample(img, sx - d, sy + d);
			out.p[(size_t)y * out.w + x] = s / 8;
		}
	return out;
}

static Image up(const Image &img, double o)
{
	static const double taps[8][3] = {{-2, 0, 1}, {-1, 1, 2}, {0, 2, 1}, {1, 1, 2}, {2, 0, 1}, {1, -1, 2}, {0, -2, 1}, {-1, -1, 2}};
	Image out(img.w * 2, img.h * 2);
	double d = 0.5 * o;
	for (int y = 0; y < out.h; y++)
		for (int x = 0; x < out.w; x++) {
			double sx = (x + 0.5) / 2, sy = (y + 0.5) / 2, s = 0;
			for (auto &t : taps)
				s += sample(img, sx + t[0] * d, sy + t[1] * d) * t[2];
			out.p[(size_t)y * out.w + x] = s / 12;
		}
	return out;
}

static Image blur(Image img, int iterations, double o)
{
	for (int i = 0; i < iterations; i++)
		img = down(img, o);
	for (int i = 0; i < iterations; i++)
		img = up(img, o);
	return img;
}

// initBlurStrengthValues: 15 steps spread over the four downsample levels.
static std::vector<std::pair<int, double>> strengths()
{
	const double offsets[4][2] = {{1, 2}, {2, 3}, {2, 5}, {3, 8}};
	double total = 0;
	for (auto &o : offsets)
		total += o[1] - o[0];
	int remaining = 15;
	std::vector<std::pair<int, double>> table;
	for (int i = 0; i < 4; i++) {
		double a = offsets[i][0], b = offsets[i][1];
		int n = (int)std::ceil((b - a) / total * 15);
		remaining -= n;
		if (remaining < 0)
			n += remaining;
		for (int j = 1; j <= n; j++)
			table.push_back({i + 1, a + (b - a) / n * j});
	}
	return table;
}

int main()
{
	const int N = 1536;
	Image impulse(N, N);
	impulse.p[(size_t)(N / 2) * N + N / 2] = 1;
	auto table = strengths();
	printf("strength iterations offset   sigma  edge-max  edge-rms  (levels of 255)\n");
	for (int s = 1; s <= 15; s++) {
		auto [iterations, offset] = table[s - 1];
		Image out = blur(impulse, iterations, offset);
		double sum = 0;
		for (double v : out.p)
			sum += v;
		// The horizontal profile: the blur of a vertical line, normalized.
		std::vector<double> profile(N, 0);
		for (int y = 0; y < N; y++)
			for (int x = 0; x < N; x++)
				profile[x] += out.at(x, y) / sum;
		double cx = 0, var = 0;
		for (int x = 0; x < N; x++)
			cx += profile[x] * x;
		for (int x = 0; x < N; x++)
			var += profile[x] * (x - cx) * (x - cx);
		double sigma = std::sqrt(var);
		// A black-to-white edge blurred by each: the running sums of the two profiles.
		double kawase = 0, gauss = 0, worst = 0, squares = 0;
		int counted = 0;
		for (int x = 0; x < N; x++) {
			kawase += profile[x];
			gauss = 0.5 * std::erfc(-(x + 0.5 - cx) / (sigma * std::sqrt(2.0)));
			double diff = std::fabs(kawase - gauss) * 255;
			worst = std::max(worst, diff);
			if (std::fabs(x - cx) <= 4 * sigma) {
				squares += diff * diff;
				counted++;
			}
		}
		printf("%8d %10d %6.3f %7.2f %9.2f %9.2f\n", s, iterations, offset, sigma, worst, std::sqrt(squares / counted));
	}
	return 0;
}
