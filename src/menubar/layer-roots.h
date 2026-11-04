#ifndef MAK4_LAYER_ROOTS_H
#define MAK4_LAYER_ROOTS_H

/* Requires CoreFoundation and objc/objc.h. Main-thread ownership. */
struct mak4_layer_roots {
	CFArrayRef contexts, tops, roots, owners;
	int dirty;
	unsigned long scans;
};

#ifdef __cplusplus
extern "C" {
#endif

int mak4_layer_named(id layer, const char *name);
id mak4_layer_child(id layer, const char *name);
/* Borrowed roots; allocation failure preserves the cache and returns NULL. */
CFArrayRef mak4_layer_roots_get(struct mak4_layer_roots *cache);
void mak4_layer_roots_clear(struct mak4_layer_roots *cache);

#ifdef __cplusplus
}
#endif
#endif
