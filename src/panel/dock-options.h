/* Requires AppKit. */
#import <AppKit/AppKit.h>

NSArray<NSURL *> *mak4_dock_recent_documents_at(NSString *directory,
    NSString *bundle, NSUInteger limit);
NSArray<NSURL *> *mak4_dock_recent_documents(NSString *bundle,
    NSUInteger limit);
int mak4_dock_opens_at_login(NSURL *app);
void mak4_dock_set_opens_at_login(NSURL *app, int on);
NSString *mak4_dock_current_space(void);
NSString *mak4_dock_space_binding(NSString *bundle);
void mak4_dock_set_space_binding(NSString *bundle, NSString *value);
void mak4_dock_set_space_binding_for_pids(NSString *bundle, NSString *value,
    NSArray<NSNumber *> *pids);
void mak4_dock_set_kept(NSURL *app, NSString *bundle, NSString *label,
    int keep);
NSArray *mak4_dock_update_other_rows(NSArray *rows, NSURL *target,
    NSString *key, NSNumber *value, int remove);
void mak4_dock_set_other_option(NSURL *target, NSString *key, NSNumber *value);
void mak4_dock_remove_other(NSURL *target);
NSArray<NSMenuItem *> *mak4_dock_plugin_items(NSURL *app);
void mak4_dock_show_all_windows(NSRunningApplication *app);
void mak4_dock_hide_others(NSArray<NSNumber *> *keepPids);
void mak4_dock_relaunch_finder(NSRunningApplication *finder);
