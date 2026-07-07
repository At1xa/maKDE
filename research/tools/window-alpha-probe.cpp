// Read SkyLight's effective alpha from synthetic window fields; no desktop changes.
#include "../../src/menubar/server-height.hpp"
#include <cmath>
#include <cstdio>

int
main(void)
{
	constexpr serverHeight::Routine routine = {
		0x185de68f0, {0xd503237f, 0xd10103ff, 0xa9024ff4, 0xa9037bfd}
	};
	struct Case { float client, system, space, want; };
	const Case cases[] = {
		{1, 1, 1, 1}, {0, 1, 1, 0}, {1, 0, 1, 0},
		{1, 1, 0, 0}, {.5f, .5f, .5f, .125f},
		{-1, 1, 1, 0}, {2, 1, 1, 1}
	};
	alignas(16) unsigned char window[0x1a0] = {};
	int status = 0;

	try {
		auto effective = reinterpret_cast<float (*)(const void *)>(serverHeight::resolve(routine));
		for (const Case &k : cases) {
			memcpy(window + 0x190, &k.client, sizeof k.client);
			memcpy(window + 0x194, &k.system, sizeof k.system);
			memcpy(window + 0x198, &k.space, sizeof k.space);
			float result = effective(window);
			bool ok = std::isfinite(result) && result == k.want;
			printf("%s: client %g system %g space %g -> %g (want %g)\n",
			    ok ? "PASS" : "FAIL", k.client, k.system, k.space, result, k.want);
			if (!ok)
				status = 1;
		}
	} catch (const std::exception &e) {
		fprintf(stderr, "window-alpha-probe: %s\n", e.what());
		return 2;
	}
	return status;
}
