#import <QuartzCore/QuartzCore.h>
#include <math.h>
#include <stdio.h>

#include "../src/panel/tray-art.h"
#include "../src/panel/tray-expander.h"

#define CHECK(e) do { if (!(e)) { printf("%s:%d: failed %s\n", __FILE__, \
    __LINE__, #e); return 1; } } while (0)

static CALayer *named(CALayer *layer, NSString *name);

static CALayer *
named(CALayer *layer, NSString *name)
{
	for (CALayer *g in layer.sublayers)
		if ([g.name isEqual:name])
			return g;
	return nil;
}

int
main(int argc, char **argv)
{
	CALayer *layer, *down, *up;
	CABasicAnimation *turn;

	CHECK(argc == 2);
	tray_art_root(argv[1]);
	layer = [CALayer layer];
	/* The first state is set without animating. */
	tray_expander_show((__bridge void *)layer, 30, 48, 2, 0, 0);
	CHECK(layer.sublayers.count == 2);
	down = named(layer, @"down");
	up = named(layer, @"up");
	CHECK(down.contents && up.contents && down.opacity == 1);
	CHECK(up.opacity == 0 && !down.animationKeys.count);
	CHECK(CGPointEqualToPoint(down.position, CGPointMake(15, 24)));
	/* Expanding turns both arrows half a turn over 100 ms. */
	tray_expander_show((__bridge void *)layer, 30, 48, 2, 1, 0);
	CHECK(down.opacity == 0 && up.opacity == 1);
	turn = (CABasicAnimation *)[down animationForKey:@"rotation"];
	CHECK(turn && fabs(turn.duration - 0.1) < 1e-9);
	CHECK(fabs([turn.toValue doubleValue] - M_PI) < 1e-9);
	CHECK([[up valueForKeyPath:@"transform.rotation.z"] doubleValue] == 0);
	/* The same state adds nothing; hover swaps artwork only. */
	[down removeAllAnimations];
	tray_expander_show((__bridge void *)layer, 30, 48, 2, 1, 1);
	CHECK(!down.animationKeys.count && layer.sublayers.count == 2);
	tray_expander_clear((__bridge void *)layer);
	CHECK(!named(layer, @"down") && !named(layer, @"up"));
	printf("PASS: expander arrows set, turn over 100 ms on a change and "
	    "clear\n");
	return 0;
}
