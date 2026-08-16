// The equivalent Gaussian sigma in pixels for each KWin BlurStrength, which feeds
// blurSigma in src/menubar/panel-background.hpp, and how far the blur differs from
// that Gaussian across a black-to-white edge, in 8-bit levels: Core Animation's
// backdrop blur is Gaussian, so equal width still leaves the shapes apart.
#include <cstdio>
#include "kawase.hpp"

int main()
{
	auto table = kawase::strengths();
	printf("strength iterations offset   sigma  edge-max  edge-rms  (levels of 255)\n");
	for (int s = 1; s <= 15; s++) {
		auto [iterations, offset] = table[s - 1];
		kawase::Profile p = kawase::profile(s);
		double kawase = 0, worst = 0, squares = 0;
		int counted = 0;
		for (size_t x = 0; x < p.mass.size(); x++) {
			kawase += p.mass[x];
			double gauss = 0.5 * std::erfc(-(x + 0.5 - p.centre) / (p.sigma * std::sqrt(2.0)));
			double diff = std::fabs(kawase - gauss) * 255;
			worst = std::max(worst, diff);
			if (std::fabs(x - p.centre) <= 4 * p.sigma) {
				squares += diff * diff;
				counted++;
			}
		}
		printf("%8d %10d %6.3f %7.2f %9.2f %9.2f\n", s, iterations, offset, p.sigma, worst, std::sqrt(squares / counted));
	}
	return 0;
}
