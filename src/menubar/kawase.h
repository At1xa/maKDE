/*
 * Requires stddef.h, stdint.h and stdio.h.
 *
 * KWin's dual Kawase blur for every blurred backdrop, inside QuartzCore's
 * renderer in WindowServer (kawase.c). Call these on WindowServer's main
 * queue.
 */
#ifndef MAK4_KAWASE_H
#define MAK4_KAWASE_H

/* Passive hooks only count the marked filters they see; active blurs them. */
enum { MAK4_KAWASE_OFF, MAK4_KAWASE_PASSIVE, MAK4_KAWASE_ACTIVE };

/* Writes words over code: count instructions at address. */
typedef void (*Mak4KawasePatch)(uint32_t *address, const uint32_t *words,
                                size_t count);

/* KWin's Effect-blur and Background Contrast settings (milli-units for
 * saturation, contrast and intensity; 1000 is identity). */
struct Mak4KawaseSettings {
	int strength, saturation, noise, contrast, intensity;
};

/* Each returns NULL, or why nothing changed; reports go to out. */
const char *mak4_kawase_install(Mak4KawasePatch patch, int mode,
                                const struct Mak4KawaseSettings *settings,
                                FILE *out);
const char *mak4_kawase_remove(Mak4KawasePatch patch, FILE *out);
void mak4_kawase_report(FILE *out);
/* The last marked backdrops: rects, scales and whether KWin's passes ran. */
void mak4_kawase_trace(FILE *out);
/* Whether any QuartzCore instruction is still this module's. */
int mak4_kawase_hooked(void);
/* After hooks are removed and the image's call group has drained. */
void mak4_kawase_destroy(void);
#ifdef MAK4_KAWASE_PROBE
void mak4_kawase_probe_dirty(const int *rect);
unsigned mak4_kawase_probe_partial(void);
#endif

#endif
