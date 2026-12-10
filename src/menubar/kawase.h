/* KWin dual Kawase blur in QuartzCore (WindowServer main queue).
 * Requires stddef.h, stdint.h and stdio.h. */
#define MAK4_KAWASE_OFF 0
#define MAK4_KAWASE_PASSIVE 1
#define MAK4_KAWASE_ACTIVE 2
struct Mak4KawaseSettings {
	int strength, saturation, noise, contrast, intensity;
};
extern const int *mak4_kd;
extern unsigned mak4_kpc;
#define mak4_kawase_probe_dirty(r) (mak4_kd = (r))
#define mak4_kawase_probe_partial() \
        __atomic_load_n(&mak4_kpc, __ATOMIC_RELAXED)
