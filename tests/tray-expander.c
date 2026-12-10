#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

#include "../src/objc.h"
#include "../src/panel/tray-applets.h"

#define CHECK(e)                                                              \
        do {                                                                  \
                if (!(e)) {                                                   \
                        printf("%s:%d: failed %s\n", __FILE__, __LINE__, #e); \
                        return 1;                                             \
                }                                                             \
        } while (0)

static id
named(id layer, const char *name)
{
	id subs = MSG(id, layer, "sublayers"), g, gname;
	unsigned long i, n = mak4_count(subs);

	for (i = 0; i < n; i++) {
		g = mak4_at(subs, i);
		gname = MSG(id, g, "name");
		if (mak4_kind(gname, "NSString") &&
		    !strcmp(MSG(const char *, gname, "UTF8String"), name))
			return g;
	}
	return nil;
}

int
main(int argc, char **argv)
{
	id layer, down, up, turn, rot;
	void *pool;

	CHECK(argc == 2);
	pool = objc_autoreleasePoolPush();
	tray_art_root(argv[1]);
	layer = MSG(id, CLS("CALayer"), "layer");
	/* The first state is set without animating. */
	tray_expander_show(layer, 30, 48, 2, 0, 0);
	CHECK(mak4_count(MSG(id, layer, "sublayers")) == 2);
	down = named(layer, "down");
	up = named(layer, "up");
	CHECK(MSG(id, down, "contents") && MSG(id, up, "contents") &&
	      MSG(float, down, "opacity") == 1.0f);
	CHECK(MSG(float, up, "opacity") == 0.0f &&
	      !mak4_count(MSG(id, down, "animationKeys")));
	CHECK(CGPointEqualToPoint(MSG(CGPoint, down, "position"),
	                          CGPointMake(15, 24)));
	/* Expanding turns both arrows half a turn over 100 ms. */
	tray_expander_show(layer, 30, 48, 2, 1, 0);
	CHECK(MSG(float, down, "opacity") == 0.0f &&
	      MSG(float, up, "opacity") == 1.0f);
	turn = MSG1(id, down, "animationForKey:", id, STR("rotation"));
	CHECK(turn && fabs(MSG(double, turn, "duration") - 0.1) < 1e-9);
	CHECK(fabs(mak4_double(MSG(id, turn, "toValue")) - M_PI) < 1e-9);
	rot = MSG1(id, up, "valueForKeyPath:", id,
	           STR("transform.rotation.z"));
	CHECK(mak4_double(rot) == 0);
	/* The same state adds nothing; hover swaps artwork only. */
	MSG(void, down, "removeAllAnimations");
	tray_expander_show(layer, 30, 48, 2, 1, 1);
	CHECK(!mak4_count(MSG(id, down, "animationKeys")) &&
	      mak4_count(MSG(id, layer, "sublayers")) == 2);
	/* Collapsing flips arrows back down. */
	tray_expander_show(layer, 30, 48, 2, 0, 0);
	CHECK(MSG(float, down, "opacity") == 1.0f &&
	      MSG(float, up, "opacity") == 0.0f &&
	      MSG1(id, down, "animationForKey:", id, STR("rotation")));
	tray_expander_clear(layer);
	CHECK(!named(layer, "down") && !named(layer, "up"));
	objc_autoreleasePoolPop(pool);
	printf("PASS: expander arrows set, turn over 100 ms on a change and "
	       "clear\n");
	return 0;
}
