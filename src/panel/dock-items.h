/*
 * Immutable, serializable input/output for the panel's task applet. No Dock
 * tile pointers or native rendering dependency crosses this boundary.
 * Requires AppKit and stdint.h in Objective-C, or objc/runtime.h in C.
 */
#ifdef __OBJC__
#import <AppKit/AppKit.h>
#import "task-model.h"

NSArray<NSDictionary *> *
mak4_dock_merge(NSDictionary *preferences,
                NSArray<NSDictionary *> *applications);
NSDictionary *mak4_dock_preferences(void);
NSArray<NSDictionary *> *mak4_dock_applications(void);

typedef NS_ENUM(NSUInteger, MAK4DockAction) {
	MAK4DockActionOpen,
	MAK4DockActionReveal
};

@interface MAK4DockItems : NSObject <MAK4TaskModelSource>
@property(nonatomic, readonly) NSArray<NSDictionary *> *items;
@property(nonatomic, readonly) NSUInteger revision;
/* Application badge labels by pid (MAK4DockBadges); items carry "badge". */
@property(nonatomic, copy) NSDictionary<NSNumber *, NSString *> *badges;
@property(nonatomic, copy) void (^changed)
	(NSArray<NSDictionary *> *items, NSUInteger revision);
/*
 * Multiple displays share one event source and immutable snapshot. A
 * subscription keeps collection active until removed; start/stop is separate.
 */
- (id)subscribe:(void (^)(NSArray<NSDictionary *> *items,
                          NSUInteger revision))callback;
- (void)unsubscribe:(id)token;
- (void)start;
- (void)stop;
- (void)refresh;
/*
 * Opens/reopens the exact application installation, or opens a file/folder/URL
 * through LaunchServices. Running applications still get native reopen.
 * No action is performed while collecting or watching the model.
 */
- (void)openItem:(NSString *)identity completion:(void (^)(NSError *))done;
/* Fresh context actions for this item/installation and its running windows. */
- (NSMenu *)contextMenuForItem:(NSString *)identity;
- (NSMenu *)contextMenuForItem:(NSString *)identity
		     displayID:(CGDirectDisplayID)displayID;
/*
 * Reveal accepts file URLs only. Completion confirms dispatch to Finder,
 * not a Finder-window or selection acknowledgment (Workspace exposes none).
 */
- (void)performAction:(MAK4DockAction)action
		 item:(NSString *)identity
	   completion:(void (^)(NSError *error))completion;
@end
#else
enum {
	MAK4DockActionOpen = 0,
	MAK4DockActionReveal = 1
};
typedef unsigned long MAK4DockAction;

id mak4_dock_merge(id preferences, id applications);
id mak4_dock_preferences(void);
id mak4_dock_applications(void);
Class mak4_dock_items_class(void);
id mak4_dock_items_create(void);
#endif
