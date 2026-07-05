// KWin 6.4.6 dual Kawase blur (plugins/blur shaders, initBlurStrengthValues) in double
// precision, and its pipeline in blur.cpp, shared by the blur probes.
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
	int fx0 = (int)std::floor(x), fy0 = (int)std::floor(y);
	int x0 = std::clamp(fx0, 0, img.w - 1), y0 = std::clamp(fy0, 0, img.h - 1);
	int x1 = std::clamp(fx0 + 1, 0, img.w - 1), y1 = std::clamp(fy0 + 1, 0, img.h - 1);
	double fx = x - fx0, fy = y - fy0;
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

// One KWin pass into a w x h target; uv spans the source, halfpixel is the source's.
inline Image pass(const Image &src, int w, int h, double offset, bool down)
{
	static const double taps[8][3] = {{-2, 0, 1}, {-1, 1, 2}, {0, 2, 1}, {1, 1, 2}, {2, 0, 1}, {1, -1, 2}, {0, -2, 1}, {-1, -1, 2}};
	Image out(w, h);
	double d = 0.5 * offset;
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			double sx = (x + 0.5) * src.w / w, sy = (y + 0.5) * src.h / h, s = 0;
			if (down)
				s = (sample(src, sx, sy) * 4 + sample(src, sx - d, sy - d) + sample(src, sx + d, sy + d) +
				    sample(src, sx + d, sy - d) + sample(src, sx - d, sy + d)) / 8;
			else {
				for (auto &t : taps)
					s += sample(src, sx + t[0] * d, sy + t[1] * d) * t[2];
				s /= 12;
			}
			out.p[(size_t)y * w + x] = s;
		}
	return out;
}
// blur.cpp on a device-pixel background at the given scale: a GL_LINEAR blit to logical
// size, levels of qRound(size / 2^i), the last upsample at device size.
inline Image kwin(const Image &device, int scale, int strength)
{
	auto [iterations, offset] = strengths()[strength - 1];
	int lw = device.w / scale, lh = device.h / scale;
	Image logical(lw, lh);
	for (int y = 0; y < lh; y++)
		for (int x = 0; x < lw; x++) {
			double s = 0;
			for (int j = 0; j < scale; j++)
				for (int i = 0; i < scale; i++)
					s += device.at(x * scale + i, y * scale + j);
			logical.p[(size_t)y * lw + x] = s / (scale * scale);
		}
	std::vector<Image> levels{logical};
	for (int i = 1; i <= iterations; i++)
		levels.push_back(pass(levels.back(), (int)std::lround(lw / double(1 << i)), (int)std::lround(lh / double(1 << i)), offset, true));
	Image cur = levels[iterations];
	for (int i = iterations; i > 1; i--)
		cur = pass(cur, levels[i - 1].w, levels[i - 1].h, offset, false);
	return pass(cur, device.w, device.h, offset, false);
}
// backgroundcontrast (plugins/backgroundcontrast) with Oxygen's plasmarc values, as
// panel-background.hpp: row-major 4x5, applied to sRGB-encoded values as tex * M.
struct ColorMatrix {
	float m[20];
};
inline ColorMatrix contrastMatrix(double contrast = 0.3, double intensity = 0.5, double saturation = 1.9)
{
	const double l[3] = {.2126, .7152, .0722}, t = (1 - contrast) / 2;
	ColorMatrix out{};
	for (int row = 0; row < 3; ++row) {
		for (int col = 0; col < 3; ++col)
			out.m[row * 5 + col] = float(intensity * contrast * ((1 - saturation) * l[col] + (row == col ? saturation : 0)));
		out.m[row * 5 + 3] = float(intensity * t);
	}
	out.m[18] = 1;
	return out;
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
