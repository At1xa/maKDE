#ifndef MAK4_SOURCE_LAYOUT_H
#define MAK4_SOURCE_LAYOUT_H

/* Requires Foundation/Foundation.h in Objective-C, or objc/runtime.h in C.
 * Main thread only. */
#ifdef __OBJC__
__attribute__((objc_subclassing_restricted, objc_class_stub))
@interface MAK4SourceLayouts : NSObject
- (void)forgetPort:(NSString *)port;
- (void)clear;
- (void)publish:(NSDictionary *)layouts
    sender:(BOOL (^)(NSString *port, NSArray *frames))sender;
@end
#endif

#endif
