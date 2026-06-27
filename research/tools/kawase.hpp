// KWin 6.4.6 dual Kawase blur (plugins/blur shaders, initBlurStrengthValues) in double
// precision, shared by kawase-sigma.cpp and backdrop-edge-probe.mm.
#pragma once
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace kawase {
struct Image {
	int w, h;
	std::vector<double> p;
	Image(int w, int h) : w(w), h(h), p((size_t)w * h) {}
	double at(int x, int y) const { return p[(size_t)y * w + x]; }
};

// Bilinear, clamped to the edge; x and y in pixel units, centres at i + 0.5.
inline double sample(const Image &img, double x, double y)
{
	x -= 0.5;
	y -= 0.5;
	int x0 = std::clamp((int)std::floor(x), 0, img.w - 1), y0 = std::clamp((int)std::floor(y), 0, img.h - 1);
	int x1 = std::clamp(x0 + 1, 0, img.w - 1), y1 = std::clamp(y0 + 1, 0, img.h - 1);
	double fx = std::clamp(x - std::floor(x), 0.0, 1.0), fy = std::clamp(y - std::floor(y), 0.0, 1.0);
	return img.at(x0, y0) * (1 - fx) * (1 - fy) + img.at(x1, y0) * fx * (1 - fy) +
	    img.at(x0, y1) * (1 - fx) * fy + img.at(x1, y1) * fx * fy;
}

inline Image down(const Image &img, double o)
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

inline Image up(const Image &img, double o)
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

inline Image blur(Image img, int iterations, double o)
{
	for (int i = 0; i < iterations; i++)
		img = down(img, o);
	for (int i = 0; i < iterations; i++)
		img = up(img, o);
	return img;
}

// initBlurStrengthValues: 15 steps spread over the four downsample levels.
inline std::vector<std::pair<int, double>> strengths()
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

// The horizontal profile of the blurred impulse (the blur of a vertical line),
// normalized, with its centroid.
struct Profile {
	std::vector<double> mass;
	double centre = 0, sigma = 0;
	// The share of the line left of position p, each pixel's mass spread over [i, i + 1).
	double left(double p) const
	{
		int i = (int)std::floor(p);
		if (i < 0)
			return 0;
		if (i >= (int)mass.size())
			return 1;
		double sum = 0;
		for (int k = 0; k < i; k++)
			sum += mass[k];
		return sum + mass[i] * (p - i);
	}
};

inline Profile profile(int strength, int n = 1536)
{
	Image impulse(n, n);
	impulse.p[(size_t)(n / 2) * n + n / 2] = 1;
	auto [iterations, offset] = strengths()[strength - 1];
	Image out = blur(impulse, iterations, offset);
	Profile r;
	r.mass.assign(n, 0);
	double sum = 0;
	for (double v : out.p)
		sum += v;
	for (int y = 0; y < n; y++)
		for (int x = 0; x < n; x++)
			r.mass[x] += out.at(x, y) / sum;
	double var = 0;
	for (int x = 0; x < n; x++)
		r.centre += r.mass[x] * x;
	for (int x = 0; x < n; x++)
		var += r.mass[x] * (x - r.centre) * (x - r.centre);
	r.sigma = std::sqrt(var);
	return r;
}
}
