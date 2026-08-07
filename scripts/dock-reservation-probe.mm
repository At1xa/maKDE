// Read the session's existing Dock reservation. No setter, injection or GUI windows.
// ABI evidence: research/dock-reservation.json and the matching SkyLight exports.
#import <AppKit/AppKit.h>
#include <mach-o/loader.h>
#include <dlfcn.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>

static constexpr unsigned char expectedUUID[]={
    0x99,0x5b,0xcb,0xdd,0x56,0x56,0x3d,0x16,0xbf,0xa1,0x0a,0xb3,0x57,0xc2,0xa1,0x3e};
static bool matchingImage(void *symbol){
    Dl_info info{};
    if(!dladdr(symbol,&info) || !info.dli_fbase)return false;
    auto header=(const mach_header_64 *)info.dli_fbase;
    if(header->magic!=MH_MAGIC_64)return false;
    const unsigned char *at=(const unsigned char *)(header+1),*end=at+header->sizeofcmds;
    for(uint32_t i=0;i<header->ncmds;++i){
        if((size_t)(end-at)<sizeof(load_command))return false;
        auto command=(const load_command *)at;
        if(command->cmdsize<sizeof(load_command) || command->cmdsize>(size_t)(end-at))return false;
        if(command->cmd==LC_UUID && command->cmdsize>=sizeof(uuid_command))
            return !memcmp(((const uuid_command *)command)->uuid,expectedUUID,sizeof expectedUUID);
        at+=command->cmdsize;
    }
    return false;
}
static NSArray *displays(){
    NSMutableArray *out=[NSMutableArray new];
    for(NSScreen *screen in NSScreen.screens)
        [out addObject:@{@"id":screen.deviceDescription[@"NSScreenNumber"] ?: @0,
                        @"frame":NSStringFromRect(screen.frame),
                        @"visibleFrame":NSStringFromRect(screen.visibleFrame)}];
    return out;
}
int main(){@autoreleasepool{try{
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    void *library=dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight",RTLD_LAZY|RTLD_LOCAL);
    if(!library)throw std::runtime_error("SkyLight is unavailable");
    void *symbol=dlsym(library,"SLSGetDockRectWithOrientation");
    if(!symbol || !matchingImage(symbol))throw std::runtime_error("SkyLight UUID does not match the analyzed image; getter not called");
    using MainConnection=uint32_t(*)(void);
    auto mainConnection=(MainConnection)dlsym(library,"SLSMainConnectionID");
    if(!mainConnection)mainConnection=(MainConnection)dlsym(library,"CGSMainConnectionID");
    if(!mainConnection)throw std::runtime_error("Main connection getter is unavailable");
    // Verified client writes CGRect's four doubles and two 32-bit out parameters.
    // The function returns void and writes a null rect on a failed Mach reply.
    using GetDockRect=void(*)(uint32_t,CGRect *,uint32_t *,uint32_t *);
    NSArray *before=displays();
    CGRect rect=CGRectNull;uint32_t reason=UINT32_MAX,orientation=UINT32_MAX;
    ((GetDockRect)symbol)(mainConnection(),&rect,&reason,&orientation);
    if(CGRectIsNull(rect) || !std::isfinite(rect.origin.x) || !std::isfinite(rect.origin.y) ||
       !std::isfinite(rect.size.width) || !std::isfinite(rect.size.height) ||
       reason==UINT32_MAX || orientation==UINT32_MAX)
        throw std::runtime_error("Dock rectangle getter did not return a valid reply");
    NSArray *after=displays();
    NSDictionary *report=@{
        @"image_uuid":@"995bcbdd56563d16bfa10ab357c2a13e",
        @"operation":@"SLSGetDockRectWithOrientation",
        @"rectangle":@{@"x":@(rect.origin.x),@"y":@(rect.origin.y),
                        @"width":@(rect.size.width),@"height":@(rect.size.height)},
        @"reason":@(reason),@"orientation":@(orientation),
        @"displays":after,@"visible_frames_unchanged":@([before isEqual:after])};
    NSData *json=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted error:nil];
    if(!json)throw std::runtime_error("Cannot encode probe results");
    fwrite(json.bytes,1,json.length,stdout);fputc('\n',stdout);
    return 0;
}catch(const std::exception &error){fprintf(stderr,"ERROR: %s\n",error.what());return 1;}}}
