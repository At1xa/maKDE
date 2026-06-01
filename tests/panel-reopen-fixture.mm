#import <AppKit/AppKit.h>
@interface ReopenFixture : NSObject <NSApplicationDelegate>
@property NSString *report;
@property NSWindow *window;
@property NSUInteger reopens;
@end
@implementation ReopenFixture
- (void)noop:(id)sender{(void)sender;}
- (void)write {
 NSDictionary *state=@{@"pid":@(NSProcessInfo.processInfo.processIdentifier),@"reopens":@(self.reopens),@"visibleWindow":@(self.window.visible)};
 [[NSJSONSerialization dataWithJSONObject:state options:0 error:nil] writeToFile:self.report atomically:YES];
}
- (void)applicationDidFinishLaunching:(NSNotification *)note {
 (void)note;[self write];
 [NSTimer scheduledTimerWithTimeInterval:60 repeats:NO block:^(NSTimer *){[NSApp terminate:nil];}];
}
- (BOOL)applicationShouldOpenUntitledFile:(NSApplication *)sender{(void)sender;return NO;}
- (BOOL)applicationShouldHandleReopen:(NSApplication *)sender hasVisibleWindows:(BOOL)visible {
 (void)sender;(void)visible;++self.reopens;
 if(!self.window){self.window=[[NSWindow alloc] initWithContentRect:NSMakeRect(200,200,320,160) styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:NO];self.window.releasedWhenClosed=NO;self.window.title=@"mak4 reopen test";}
 [self.window makeKeyAndOrderFront:nil];[self write];return NO;
}
@end
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=2 && !(argc==3 && !strcmp(argv[2],"--menus")))return 2;
 [NSApplication sharedApplication];ReopenFixture *delegate=[ReopenFixture new];delegate.report=[NSString stringWithUTF8String:argv[1]];NSApp.delegate=delegate;
 // --menus: a standard macOS menu bar (application, File, Edit, View, Window, Help)
 // for integrated Global Menu tests. Reopen tests keep the menu-less fixture.
 if(argc==3){
  NSMenu *bar=[NSMenu new];
  for(NSArray *spec in @[@[@"PanelReopen",@"Quit PanelReopen"],@[@"File",@"New"],@[@"Edit",@"Copy"],@[@"View",@"Show Toolbar"],@[@"Window",@"Minimize"],@[@"Help",@"PanelReopen Help"]]){
   NSMenuItem *top=[NSMenuItem new];NSMenu *menu=[[NSMenu alloc] initWithTitle:spec[0]];top.title=spec[0];
   NSMenuItem *action=[menu addItemWithTitle:spec[1] action:[spec[0] isEqual:@"PanelReopen"]?@selector(terminate:):@selector(noop:) keyEquivalent:@""];
   if(![spec[0] isEqual:@"PanelReopen"])action.target=delegate;
   top.submenu=menu;[bar addItem:top];
  }
  NSApp.mainMenu=bar;
 }
 [NSApp run];return 0;
}}
