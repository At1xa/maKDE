#pragma once
#include "native-presentation.hpp"
#include <string>
#include <vector>
#include <stdexcept>

namespace menuSpaces {
// Native rebuild_one_menu_bar -> managed_space_add_window: ordinary desktop
// output belongs to its desktop; fullscreen output belongs to the WallSpace.
// These are owned client windows, never WindowServer's own CGXWindow objects.
struct Target {
    __strong NSScreen *screen=nil;
    uint32_t display=0;
    uint64_t parent=0,space=0;
    bool fullscreen=false;
    std::string key() const {return std::to_string(display)+":"+std::to_string(space);}
};
inline std::vector<Target> targets(NSArray *topology=nil) {
    if(!topology)topology=nativePresentation::managedDisplays();
    std::vector<Target> result;
    for(NSScreen *screen in NSScreen.screens){
        uint32_t display=[screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
        CFUUIDRef uuid=CGDisplayCreateUUIDFromDisplayID(display);
        NSString *identifier=uuid?CFBridgingRelease(CFUUIDCreateString(nullptr,uuid)):nil;
        if(uuid)CFRelease(uuid);
        for(NSDictionary *entry in topology){
            if(![entry[@"Display Identifier"] isEqual:identifier] &&
               !(topology.count==1 && [entry[@"Display Identifier"] isEqual:@"Main"]))continue;
            for(NSDictionary *space in entry[@"Spaces"]){
                int type=[space[@"type"] intValue];
                uint64_t parent=[space[@"id64"] unsignedLongLongValue],output=parent;
                if(type==4){
                    NSDictionary *wall=space[@"WallSpace"];
                    if([wall[@"type"] intValue]!=6)continue;
                    output=[wall[@"id64"] unsignedLongLongValue];
                }else if(type!=0)continue;
                if(parent && output)result.push_back({screen,display,parent,output,type==4});
            }
        }
    }
    return result;
}
inline const void *key(){return (const void *)sel_registerName("mak4OwnedMenuSpace");}
inline Target target(NSWindow *window){
    NSDictionary *value=objc_getAssociatedObject(window,key());
    return {value[@"screen"],[value[@"display"] unsignedIntValue],
        [value[@"parent"] unsignedLongLongValue],[value[@"space"] unsignedLongLongValue],
        [value[@"fullscreen"] boolValue]};
}
inline bool current(const Target &target,NSArray *topology=nil){
    if(!target.space)return true; // Nonintegrated previews retain their own policy.
    if(!topology)topology=nativePresentation::managedDisplays();
    return [nativePresentation::displaySpace(topology,target.display)[@"id64"] unsignedLongLongValue]==target.parent;
}
inline void bind(NSWindow *window,const Target &target){
    using Connection=uint32_t(*)();
    using Assign=void(*)(uint32_t,CFArrayRef,CFArrayRef);
    static auto connection=[](){void *p=dlsym(RTLD_DEFAULT,"SLSMainConnectionID");return nativePresentation::matchingSkyLight(p)?(Connection)p:nullptr;}();
    static auto add=[](){void *p=dlsym(RTLD_DEFAULT,"SLSAddWindowsToSpaces");return nativePresentation::matchingSkyLight(p)?(Assign)p:nullptr;}();
    static auto remove=[](){void *p=dlsym(RTLD_DEFAULT,"SLSRemoveWindowsFromSpaces");return nativePresentation::matchingSkyLight(p)?(Assign)p:nullptr;}();
    if(!connection || !add || !remove || !target.space)throw std::runtime_error("Native menu-Space assignment unavailable");
    Target previous=menuSpaces::target(window);
    if(previous.space==target.space && previous.display==target.display && previous.screen==target.screen)return;
    if(previous.space!=target.space || previous.display!=target.display){
        [window orderOut:nil];
        // Stationary: Mission Control leaves it in place, like Apple's menu bar, instead of moving it
        // into the window overview; the Dock's menu-bar fade (dock/menubar-fade.hpp) fades it.
        window.collectionBehavior=NSWindowCollectionBehaviorManaged|NSWindowCollectionBehaviorStationary|NSWindowCollectionBehaviorIgnoresCycle;
        NSArray *windows=@[@(window.windowNumber)];
        uint32_t cid=connection();
        add(cid,(__bridge CFArrayRef)windows,(__bridge CFArrayRef)@[ @(target.space) ]);
        if(previous.space)remove(cid,(__bridge CFArrayRef)windows,(__bridge CFArrayRef)@[ @(previous.space) ]);
    }
    objc_setAssociatedObject(window,key(),@{@"screen":target.screen,@"display":@(target.display),
        @"parent":@(target.parent),@"space":@(target.space),@"fullscreen":@(target.fullscreen)},OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}
inline std::string signature(const std::vector<Target> &targets){
    std::string result;for(const auto &target:targets)result+=target.key()+";";return result;
}
// Status items retain one live native view tree. Inactive desktop representations
// hold a captured image, as native status clones do; they never take input or AX.
class DesktopCopies {
    NSMutableDictionary<NSString *,NSPanel *> *copies=[NSMutableDictionary new];
    NSImage *image=nil;
public:
    // Like Apple's NSStatusItemReplicant, a copy can take clicks for the real item:
    // with a view class set, copies use it and receive mouse events.
    Class viewClass=nil;
    bool owns(NSWindow *window)const{return window && [copies.allValues containsObject:(NSPanel *)window];}
    DesktopCopies()=default;
    DesktopCopies(const DesktopCopies&)=delete;
    DesktopCopies&operator=(const DesktopCopies&)=delete;
    void prepare(NSPanel *source,const Target &destination){bind(source,destination);}
    bool present(NSPanel *source,const std::vector<Target> &targets,const Target &active,
                 NSRect desktopFrame,bool desktopVisible){
        bool raise=false;
        if(!image || !active.fullscreen || !NSEqualSizes(image.size,source.contentView.bounds.size)){
            NSView *view=source.contentView;
            [view layoutSubtreeIfNeeded];
            NSBitmapImageRep *bitmap=[view bitmapImageRepForCachingDisplayInRect:view.bounds];
            if(bitmap){
                [view cacheDisplayInRect:view.bounds toBitmapImageRep:bitmap];
                image=[[NSImage alloc] initWithSize:view.bounds.size];[image addRepresentation:bitmap];
            }
        }
        NSMutableSet<NSString *> *wanted=[NSMutableSet new];
        for(const auto &target:targets){
            if(target.fullscreen || target.display!=active.display)continue;
            NSString *identity=@(target.key().c_str());[wanted addObject:identity];
            NSPanel *copy=copies[identity];
            if(!copy){
                copy=[[NSPanel alloc] initWithContentRect:desktopFrame styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
                copy.releasedWhenClosed=NO;copy.hidesOnDeactivate=NO;copy.hasShadow=NO;
                copy.identifier=@"mak4.status-space-copy";copy.opaque=NO;
                copy.backgroundColor=NSColor.clearColor;copy.ignoresMouseEvents=!viewClass;
                [copy setAccessibilityElement:NO];
                NSImageView *view=[[(viewClass ?: NSImageView.class) alloc] initWithFrame:NSMakeRect(0,0,desktopFrame.size.width,desktopFrame.size.height)];
                view.imageScaling=NSImageScaleAxesIndependently;[view setAccessibilityElement:NO];
                copy.contentView=view;bind(copy,target);copies[identity]=copy;
            }
            copy.level=source.level;
            if(!NSEqualRects(copy.frame,desktopFrame))[copy setFrame:desktopFrame display:NO];
            ((NSImageView *)copy.contentView).image=image;
            if(desktopVisible && image){if(!copy.visible){[copy orderFrontRegardless];raise|=target.space==active.space;}}
            else if(copy.visible)[copy orderOut:nil];
        }
        for(NSString *identity in copies.allKeys)if(![wanted containsObject:identity]){
            [copies[identity] close];[copies removeObjectForKey:identity];
        }
        return raise;
    }
    void clear(){@autoreleasepool{for(NSPanel *copy in copies.allValues){copy.identifier=nil;[copy orderOut:nil];[copy close];}[copies removeAllObjects];image=nil;}}
    void hideCurrent(const Target &target){
        NSPanel *copy=copies[@(target.key().c_str())];if(copy.visible)[copy orderOut:nil];
    }
    ~DesktopCopies(){clear();}
};
}
