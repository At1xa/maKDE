#ifndef MAK4_FADE_SOURCES_H
#define MAK4_FADE_SOURCES_H

/* Requires Foundation/Foundation.h and stdint.h. Main thread only. */
@interface MAK4FadeSources : NSObject
@property(nonatomic) BOOL publicationPending;
/* Returns YES until the registry accepts the current membership. */
- (BOOL)updateSurfaces:(NSDictionary *)surfaces;
- (NSString *)windowsOnSpace:(uint64_t)space;
@end

#endif
