#ifndef MAK4_DOCK_BADGES_H
#define MAK4_DOCK_BADGES_H

#import <Foundation/Foundation.h>

/*
 * Application badge labels from mak4-dockd (src/dock/compat-daemon.c), which
 * receives HIServices' _DSSetProcessLabel on its own service name and reports
 * JSON lines. The daemon is this object's child and exits with it.
 */
@interface MAK4DockBadges : NSObject
- (instancetype)initWithDaemon:(NSString *)path service:(NSString *)service;
/* Labels by process id, on the main queue after every change. */
@property(nonatomic, copy)
    void (^changed)(NSDictionary<NSNumber *, NSString *> *badges);
/* On the main queue each time a started daemon listens on its service. */
@property(nonatomic, copy) void (^ready)(void);
/*
 * On the main queue when a started daemon exits on its own; served is YES
 * if it held the Dock server, whose right then died with it.
 */
@property(nonatomic, copy) void (^died)(BOOL served);
@property(nonatomic, readonly) NSDictionary<NSNumber *, NSString *> *badges;
@property(nonatomic, readonly) BOOL running;
- (BOOL)start:(NSError **)error;
- (void)stop;
/* One daemon output line; exposed for tests. */
- (void)receive:(NSData *)line;
@end

#endif
