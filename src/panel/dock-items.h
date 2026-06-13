#ifndef MAK4_PANEL_DOCK_ITEMS_H
#define MAK4_PANEL_DOCK_ITEMS_H

#import <AppKit/AppKit.h>
#include <stdint.h>
#include "task-model.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Immutable, serializable input/output for the panel's task applet. No Dock tile
 * pointers or native rendering dependency crosses this boundary. */
NSArray<NSDictionary *> *mak4_dock_merge(NSDictionary *preferences,
                                         NSArray<NSDictionary *> *applications);
NSDictionary *mak4_dock_preferences(void);
NSArray<NSDictionary *> *mak4_dock_applications(void);

#ifdef __cplusplus
}
#endif

typedef NS_ENUM(NSUInteger, MAK4DockAction) {
    MAK4DockActionOpen,
    MAK4DockActionReveal
};

@interface MAK4DockItems : NSObject <MAK4TaskModelSource>
@property(nonatomic, readonly) NSArray<NSDictionary *> *items;
@property(nonatomic, readonly) NSUInteger revision;
/* Application badge labels by process id (MAK4DockBadges); items carry "badge". */
@property(nonatomic, copy) NSDictionary<NSNumber *, NSString *> *badges;
@property(nonatomic, copy) void (^changed)(NSArray<NSDictionary *> *items, NSUInteger revision);
/* Multiple displays share one event source and immutable snapshot. A subscription
 * keeps collection active until removed; explicit start/stop is an independent owner. */
- (id)subscribe:(void (^)(NSArray<NSDictionary *> *items, NSUInteger revision))callback;
- (void)unsubscribe:(id)token;
- (void)start;
- (void)stop;
- (void)refresh;
/* Opens/reopens the exact application installation, or opens a file/folder/URL
 * through LaunchServices. Running applications still receive native reopen delivery.
 * No action is performed while collecting or watching the model. */
- (void)openItem:(NSString *)identity completion:(void (^)(NSError *error))completion;
/* Fresh context actions for this exact item/installation and its running windows. */
- (NSMenu *)contextMenuForItem:(NSString *)identity;
/* Reveal accepts file URLs only. Completion confirms dispatch to Finder, not a
 * Finder-window or selection acknowledgment (Workspace exposes none). */
- (void)performAction:(MAK4DockAction)action item:(NSString *)identity completion:(void (^)(NSError *error))completion;
@end

#endif
