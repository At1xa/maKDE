#pragma once
// Display an independent NSMenu tree. The original tree remains responsible for
// actions, validation and delegate callbacks, including original item identity.
#define MAK4_POPUP_MENU MAK4_JOIN(MAK4_BAR_VIEW,_PopupMenu)
#define MAK4_POPUP_DISPLAY MAK4_JOIN(MAK4_BAR_VIEW,_PopupDisplay)
@class MAK4_POPUP_MENU;
@interface MAK4_POPUP_DISPLAY : NSMenu
@property(nonatomic,weak) MAK4_POPUP_MENU *owner;
@end
@interface MAK4_POPUP_MENU : NSObject<NSMenuDelegate>
@property(nonatomic,strong) NSMenu *source;
@property(nonatomic,strong) NSMenu *display;
@property(nonatomic,strong) NSMapTable<NSMenuItem *,NSMenuItem *> *items;
@property(nonatomic,strong) NSMutableArray<MAK4_POPUP_MENU *> *children;
@property(nonatomic,strong) NSMutableArray *observers;
@property BOOL synchronizing;
- (instancetype)initWithSource:(NSMenu *)source display:(NSMenu *)display;
- (BOOL)ownsSource:(NSMenu *)menu;
- (void)invoke:(NSMenuItem *)sender;
@end
@implementation MAK4_POPUP_DISPLAY
- (void)performActionForItemAtIndex:(NSInteger)index {
    NSMenuItem *item=index>=0 && index<self.numberOfItems?[self itemAtIndex:index]:nil;
    if(!item || !self.owner)return;
    if([self.owner.items objectForKey:item])[self.owner invoke:item];
    else if(item)[super performActionForItemAtIndex:index];
}
@end
@implementation MAK4_POPUP_MENU
- (instancetype)initWithSource:(NSMenu *)source display:(NSMenu *)display {
    if((self=[super init])){
        _source=source;_items=[NSMapTable strongToStrongObjectsMapTable];
        // Override NSMenu's documented action entry point, so choosing a copied
        // item emits exactly the original menu's action notifications once.
        MAK4_POPUP_DISPLAY *surface=[[MAK4_POPUP_DISPLAY alloc] initWithTitle:display.title];
        surface.owner=self;surface.font=display.font;surface.minimumWidth=display.minimumWidth;
        surface.showsStateColumn=display.showsStateColumn;surface.allowsContextMenuPlugIns=display.allowsContextMenuPlugIns;
        surface.userInterfaceLayoutDirection=display.userInterfaceLayoutDirection;
        NSMutableArray<NSMenuItem *> *selected=[NSMutableArray new];
        if(@available(macOS 14.0,*)){
            surface.presentationStyle=display.presentationStyle;surface.selectionMode=display.selectionMode;
            for(NSMenuItem *item in source.selectedItems){NSInteger i=[source indexOfItem:item];if(i>=0 && i<display.numberOfItems)[selected addObject:[display itemAtIndex:i]];}
        }
        for(NSMenuItem *item in display.itemArray){[display removeItem:item];[surface addItem:item];}
        if(@available(macOS 14.0,*))surface.selectedItems=selected;
        _display=surface;
        _children=[NSMutableArray new];_observers=[NSMutableArray new];
        _display.autoenablesItems=NO;_display.delegate=self;
        for(NSInteger i=0;i<MIN(source.numberOfItems,_display.numberOfItems);++i)[self wire:_display.itemArray[i] original:source.itemArray[i]];
        __weak MAK4_POPUP_MENU *weak=self;
        for(NSString *name in @[NSMenuDidAddItemNotification,NSMenuDidRemoveItemNotification,NSMenuDidChangeItemNotification]){
            id token=[NSNotificationCenter.defaultCenter addObserverForName:name object:source queue:nil usingBlock:^(NSNotification *){
                MAK4_POPUP_MENU *owner=weak;if(owner && !owner.synchronizing)[owner synchronize];
            }];[_observers addObject:token];
        }
    }
    return self;
}
- (void)dealloc {for(id token in _observers)[NSNotificationCenter.defaultCenter removeObserver:token];}
- (BOOL)ownsSource:(NSMenu *)menu {
    if(menu==self.source)return YES;
    for(MAK4_POPUP_MENU *child in self.children)if([child ownsSource:menu])return YES;
    return NO;
}
- (void)wire:(NSMenuItem *)item original:(NSMenuItem *)original {
    [self.items setObject:original forKey:item];
    item.target=self;item.action=original.action?@selector(invoke:):nullptr;
    if(original.submenu && item.submenu){
        MAK4_POPUP_MENU *child=[[MAK4_POPUP_MENU alloc] initWithSource:original.submenu display:item.submenu];
        item.submenu=child.display;[self.children addObject:child];
    }
}
- (void)copyAttributes:(NSMenuItem *)original to:(NSMenuItem *)item {
    item.title=original.title;item.attributedTitle=original.attributedTitle;
    item.image=original.image;item.state=original.state;item.enabled=original.enabled;item.hidden=original.hidden;
    item.keyEquivalent=original.keyEquivalent;item.keyEquivalentModifierMask=original.keyEquivalentModifierMask;
    item.alternate=original.alternate;item.indentationLevel=original.indentationLevel;
    item.allowsKeyEquivalentWhenHidden=original.allowsKeyEquivalentWhenHidden;
    if(@available(macOS 12.0,*)){item.allowsAutomaticKeyEquivalentLocalization=original.allowsAutomaticKeyEquivalentLocalization;item.allowsAutomaticKeyEquivalentMirroring=original.allowsAutomaticKeyEquivalentMirroring;}
    if(@available(macOS 14.0,*))item.badge=original.badge;
    item.toolTip=original.toolTip;item.tag=original.tag;item.representedObject=original.representedObject;
    item.onStateImage=original.onStateImage;item.offStateImage=original.offStateImage;item.mixedStateImage=original.mixedStateImage;
    item.target=self;item.action=original.action?@selector(invoke:):nullptr;
    NSMenu *mapped=nil;
    for(MAK4_POPUP_MENU *child in self.children)if(child.display==item.submenu){mapped=child.source;break;}
    if(mapped!=original.submenu){
        if(original.submenu){
            MAK4_POPUP_MENU *child=[[MAK4_POPUP_MENU alloc] initWithSource:original.submenu display:[original.submenu copy]];
            item.submenu=child.display;[self.children addObject:child];
        }else item.submenu=nil;
    }
}
- (void)synchronize {
    if(self.synchronizing)return;self.synchronizing=YES;
    @try{
        NSArray<NSMenuItem *> *originals=self.source.itemArray,*shown=self.display.itemArray;
        bool same=originals.count==shown.count;
        for(NSUInteger i=0;same && i<shown.count;++i)same=[self.items objectForKey:shown[i]]==originals[i];
        if(same){for(NSUInteger i=0;i<shown.count;++i)[self copyAttributes:originals[i] to:shown[i]];}
        else {
            [self.display removeAllItems];
            // Removed child delegates remain alive until the root popup finishes;
            // AppKit can still be completing their dismissal.
            for(NSMenuItem *original in originals){NSMenuItem *item=[original copy];[self.display addItem:item];[self wire:item original:original];}
        }
    }@finally{self.synchronizing=NO;}
}
- (void)invoke:(NSMenuItem *)sender {
    NSMenuItem *original=[self.items objectForKey:sender];NSMenu *menu=original.menu;
    if(!original.enabled || original.hidden || !menu)return;
    NSInteger index=[menu indexOfItem:original];if(index>=0)[menu performActionForItemAtIndex:index];
}
- (BOOL)respondsToSelector:(SEL)selector {
    id delegate=self.source.delegate;
    if(selector==@selector(menuNeedsUpdate:)){
        bool lazy=[delegate respondsToSelector:@selector(numberOfItemsInMenu:)] && [delegate respondsToSelector:@selector(menu:updateItem:atIndex:shouldCancel:)];
        return !lazy || [delegate respondsToSelector:selector];
    }
    if(selector==@selector(numberOfItemsInMenu:) || selector==@selector(menu:updateItem:atIndex:shouldCancel:))
        return [delegate respondsToSelector:@selector(numberOfItemsInMenu:)] && [delegate respondsToSelector:@selector(menu:updateItem:atIndex:shouldCancel:)];
    return [super respondsToSelector:selector];
}
- (void)menuNeedsUpdate:(NSMenu *)menu {
    (void)menu;id<NSMenuDelegate> delegate=self.source.delegate;self.synchronizing=YES;
    @try{if([delegate respondsToSelector:_cmd])[delegate menuNeedsUpdate:self.source];[self.source update];}
    @finally{self.synchronizing=NO;}
    [self synchronize];
}
- (NSInteger)numberOfItemsInMenu:(NSMenu *)menu {
    (void)menu;id<NSMenuDelegate> delegate=self.source.delegate;
    NSInteger count=[delegate respondsToSelector:_cmd]?[delegate numberOfItemsInMenu:self.source]:self.source.numberOfItems;
    // Match AppKit's original placeholders for a lazily populated source menu.
    self.synchronizing=YES;
    @try{
        while(self.source.numberOfItems<count)[self.source addItem:[[NSMenuItem alloc] initWithTitle:@"" action:nullptr keyEquivalent:@""]];
        while(self.source.numberOfItems>count && count>=0)[self.source removeItemAtIndex:self.source.numberOfItems-1];
    }@finally{self.synchronizing=NO;}
    return count;
}
- (BOOL)menu:(NSMenu *)menu updateItem:(NSMenuItem *)item atIndex:(NSInteger)index shouldCancel:(BOOL)cancel {
    (void)menu;if(index<0 || index>=self.source.numberOfItems)return NO;
    NSMenuItem *original=[self.source itemAtIndex:index];id<NSMenuDelegate> delegate=self.source.delegate;
    self.synchronizing=YES;BOOL result=NO;
    @try{if([delegate respondsToSelector:_cmd])result=[delegate menu:self.source updateItem:original atIndex:index shouldCancel:cancel];}
    @finally{self.synchronizing=NO;}
    [self.items setObject:original forKey:item];[self copyAttributes:original to:item];return result;
}
- (void)menuWillOpen:(NSMenu *)menu {
    (void)menu;id<NSMenuDelegate> delegate=self.source.delegate;if([delegate respondsToSelector:_cmd])[delegate menuWillOpen:self.source];
}
- (void)menuDidClose:(NSMenu *)menu {
    (void)menu;id<NSMenuDelegate> delegate=self.source.delegate;if([delegate respondsToSelector:_cmd])[delegate menuDidClose:self.source];
}
- (void)menu:(NSMenu *)menu willHighlightItem:(NSMenuItem *)item {
    (void)menu;id<NSMenuDelegate> delegate=self.source.delegate;
    if([delegate respondsToSelector:_cmd])[delegate menu:self.source willHighlightItem:item?[self.items objectForKey:item]:nil];
}
- (BOOL)menuHasKeyEquivalent:(NSMenu *)menu forEvent:(NSEvent *)event target:(id *)target action:(SEL *)action {
    (void)menu;id<NSMenuDelegate> delegate=self.source.delegate;
    return [delegate respondsToSelector:_cmd]?[delegate menuHasKeyEquivalent:self.source forEvent:event target:target action:action]:NO;
}
- (NSRect)confinementRectForMenu:(NSMenu *)menu onScreen:(NSScreen *)screen {
    (void)menu;id<NSMenuDelegate> delegate=self.source.delegate;
    return [delegate respondsToSelector:_cmd]?[delegate confinementRectForMenu:self.source onScreen:screen]:NSZeroRect;
}
@end
