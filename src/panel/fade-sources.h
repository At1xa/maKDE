#ifndef MAK4_FADE_SOURCES_H
#define MAK4_FADE_SOURCES_H

/* Requires Foundation/Foundation.h in Objective-C, or CoreFoundation +
 * objc/runtime.h in C, plus stdint.h. Main thread only. */
#ifdef __OBJC__
__attribute__((objc_subclassing_restricted, objc_class_stub))
@interface MAK4FadeSources : NSObject
@property(nonatomic) BOOL publicationPending;
/* Returns YES until the registry accepts the current membership. */
- (BOOL)updateSurfaces:(NSDictionary *)surfaces;
- (NSString *)windowsOnSpace:(uint64_t)space;
@end
#else
typedef CFArrayRef (*Mak4FadeSnapshotFn)(CFArrayRef windows, void *ctx);

/* Autoreleased. */
id mak4_fade_sources_create(void);
void mak4_fade_sources_set_snapshot(id sources, Mak4FadeSnapshotFn fn,
    void *ctx);
int mak4_fade_sources_pending(id sources);
void mak4_fade_sources_set_pending(id sources, int pending);
int mak4_fade_sources_update(id sources, id surfaces);
id mak4_fade_sources_windows(id sources, uint64_t space);
#endif

#endif
