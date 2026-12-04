/* Requires AppKit in Objective-C, or objc/runtime.h in C. */
#ifdef __OBJC__
#import <AppKit/AppKit.h>

NSArray<NSURL *> *mak4_dock_recent_documents_at(NSString *directory,
                                                NSString *bundle,
                                                NSUInteger limit);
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
                                     NSString *key, NSNumber *value,
                                     int remove);
void mak4_dock_set_other_option(NSURL *target, NSString *key, NSNumber *value);
void mak4_dock_remove_other(NSURL *target);
NSArray<NSMenuItem *> *mak4_dock_plugin_items(NSURL *app);
void mak4_dock_show_all_windows(NSRunningApplication *app);
void mak4_dock_hide_others(NSArray<NSNumber *> *keepPids);
void mak4_dock_relaunch_finder(NSRunningApplication *finder);
#else
id mak4_dock_recent_documents_at(id directory, id bundle, unsigned long limit);
id mak4_dock_recent_documents(id bundle, unsigned long limit);
int mak4_dock_opens_at_login(id app);
void mak4_dock_set_opens_at_login(id app, int on);
id mak4_dock_current_space(void);
id mak4_dock_space_binding(id bundle);
void mak4_dock_set_space_binding(id bundle, id value);
void mak4_dock_set_space_binding_for_pids(id bundle, id value, id pids);
void mak4_dock_set_kept(id app, id bundle, id label, int keep);
id mak4_dock_update_other_rows(id rows, id target, id key, id value,
                               int remove);
void mak4_dock_set_other_option(id target, id key, id value);
void mak4_dock_remove_other(id target);
id mak4_dock_plugin_items(id app);
void mak4_dock_show_all_windows(id app);
void mak4_dock_hide_others(id keep_pids);
void mak4_dock_relaunch_finder(id finder);
#endif
