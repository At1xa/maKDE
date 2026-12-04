/*
 * Application badge labels from mak4-dockd (src/dock/compat-daemon.c), which
 * receives HIServices' _DSSetProcessLabel on its own service name and reports
 * JSON lines. The daemon is this object's child and exits with it.
 * Requires Foundation/Foundation.h in Objective-C, or stddef.h and
 * objc/runtime.h in C. Main thread only.
 */
#ifdef __OBJC__
#import <Foundation/Foundation.h>

__attribute__((objc_subclassing_restricted, objc_class_stub))
@interface MAK4DockBadges : NSObject
- (instancetype)initWithDaemon:(NSString *)path service:(NSString *)service;
/* Labels by process id, on the main queue after every change. */
@property(nonatomic, copy) void (^changed)
	(NSDictionary<NSNumber *, NSString *> *badges);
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
#else
typedef void (*Mak4DockBadgesChangedFn)(id badges, void *ctx);
typedef void (*Mak4DockBadgesReadyFn)(void *ctx);
typedef void (*Mak4DockBadgesDiedFn)(int served, void *ctx);

/* Autoreleased. */
id mak4_dock_badges_create(const char *daemon, const char *service);
void mak4_dock_badges_set_changed(id obj, Mak4DockBadgesChangedFn fn,
                                  void *ctx);
void mak4_dock_badges_set_ready(id obj, Mak4DockBadgesReadyFn fn, void *ctx);
void mak4_dock_badges_set_died(id obj, Mak4DockBadgesDiedFn fn, void *ctx);
id mak4_dock_badges_copy(id obj);
int mak4_dock_badges_running(id obj);
int mak4_dock_badges_start(id obj, id *error);
void mak4_dock_badges_stop(id obj);
void mak4_dock_badges_receive(id obj, const char *line, size_t len);
void mak4_dock_badges_consume(id obj, const char *data, size_t len);
#endif
