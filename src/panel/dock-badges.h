#ifndef MAK4_DOCK_BADGES_H
#define MAK4_DOCK_BADGES_H

#import <Foundation/Foundation.h>

/*
 * Application badge labels from mak4-dockd (src/dock/compat-daemon.mm), which
 * receives HIServices' _DSSetProcessLabel on its own service name and reports
 * JSON lines. The daemon is this object's child and exits with it.
 */
@interface MAK4DockBadges : NSObject
- (instancetype)initWithDaemon:(NSString *)path service:(NSString *)service;
/* Labels by process id, on the main queue after every change. */
@property(nonatomic, copy)
    void (^changed)(NSDictionary<NSNumber *, NSString *> *badges);
@property(nonatomic, readonly) NSDictionary<NSNumber *, NSString *> *badges;
@property(nonatomic, readonly) BOOL running;
- (BOOL)start:(NSError **)error;
- (void)stop;
/* One daemon output line; exposed for tests. */
- (void)receive:(NSData *)line;
@end

#endif
