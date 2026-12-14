/* KWin dual Kawase blur in QuartzCore (WindowServer main queue).
 * Requires stddef.h, stdint.h and stdio.h. */
#define MKD_KAWASE_OFF 0
#define MKD_KAWASE_PASSIVE 1
#define MKD_KAWASE_ACTIVE 2
struct MkdKawaseSettings {
	int strength, saturation, noise, contrast, intensity;
};
