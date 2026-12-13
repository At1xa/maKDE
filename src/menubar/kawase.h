/* KWin dual Kawase blur in QuartzCore (WindowServer main queue).
 * Requires stddef.h, stdint.h and stdio.h. */
#define MAK4_KAWASE_OFF 0
#define MAK4_KAWASE_PASSIVE 1
#define MAK4_KAWASE_ACTIVE 2
struct Mak4KawaseSettings {
	int strength, saturation, noise, contrast, intensity;
};
