#ifndef MAK4_SOURCE_LAYOUT_H
#define MAK4_SOURCE_LAYOUT_H

/* Requires Foundation/Foundation.h. Main thread only. */
@interface MAK4SourceLayouts : NSObject
- (void)forgetPort:(NSString *)port;
- (void)clear;
- (void)publish:(NSDictionary *)layouts
    sender:(BOOL (^)(NSString *port, NSArray *frames))sender;
@end

#endif
