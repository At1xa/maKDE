// Loads the title renderer into menu owners; observes app launches without polling.
#ifdef MAK4_STATUS_CAPABILITY
#import <Foundation/Foundation.h>
#else
#import <AppKit/AppKit.h>
#endif
#include <CommonCrypto/CommonDigest.h>
#include "../inject/api.hpp"
#include "../cache-publish.h"
#include <filesystem>
#include <cstdio>
#include <cerrno>
#include <atomic>
#include <err.h>
#include <stdexcept>
#include <vector>
#include "control-client.h"

static bool sendControl(const std::string &path,pid_t pid,const std::string &command,const std::string &argument,std::string &reply){
    CFDataRef response=nullptr;
    int result=mak4_control_send_image(path.c_str(),pid,command.c_str(),argument.c_str(),&response);
    if(!result)return false;
    if(result<0)throw std::runtime_error("menu runtime delivery failed ("+std::to_string(result)+"); command was not replayed");
    if(CFDataGetLength(response))reply.assign((const char *)CFDataGetBytePtr(response),CFDataGetLength(response));
    else reply.clear();
    CFRelease(response);
    return true;
}
#include <climits>
#include <cstdint>
#include "owner-record.h"
#include "owner-batch.h"
#include "owner-set.h"
#include "../panel/ready.h"
#ifdef MAK4_STATUS_CAPABILITY
#include <servers/bootstrap.h>
#include "status-offer.h"
#endif
#include "../asset-path.h"
extern "C" char *sandbox_extension_issue_file(const char *, const char *, unsigned);
namespace fs = std::filesystem;
#ifndef MAK4_MENU_RUNTIME
#define MAK4_MENU_RUNTIME "menubar-titles"
#define MAK4_MENU_ENTRY "mak4_menubar_titles_call"
#define MAK4_MENU_STATE "menu-titles"
#define MAK4_MENU_STYLE "/assets/tray/colors"
#define MAK4_MENU_STYLE_FILE "colors"
#endif
static constexpr const char *runtimeName=MAK4_MENU_RUNTIME;
static std::string library, extension, style, stateDirectory;
static dispatch_queue_t workQueue;
// Menu/status artwork is copied into the same scoped sandbox directory as the
// runtime. Content-addressed directories reuse unchanged exported PNG pieces.
static void copyStyle(const fs::path &root,const fs::path &sourceLibrary){
    // Explicit configs may be absolute (the integrated preview owns a temporary
    // config); built-in style constants historically start with a root-relative /.
    const char *selected=getenv("MAK4_MENU_CONFIG");
    fs::path source=selected && *selected?fs::path(selected):fs::path(MAK4_MENU_STYLE).relative_path();
    if(source.is_relative())source=root/source;
    fs::path target=fs::path(style)/MAK4_MENU_STYLE_FILE;
    if(strcmp(MAK4_MENU_STYLE_FILE,"bar.json")){
        fs::copy_file(source,target,fs::copy_options::overwrite_existing);return;
    }
    NSData *bytes=[NSData dataWithContentsOfFile:@(source.c_str())];
    id parsed=bytes?[NSJSONSerialization JSONObjectWithData:bytes options:0 error:nil]:nil;
    if(![parsed isKindOfClass:NSDictionary.class]){
        fs::copy_file(source,target,fs::copy_options::overwrite_existing);return;
    }
    NSMutableDictionary *config=[parsed mutableCopy];
    // "panelAssets": false opts out of Oxygen artwork (a plain "background" fill instead).
    if(config[@"panelAssets"]==(id)kCFBooleanFalse)[config removeObjectForKey:@"panelAssets"];
    else {
        id configured=config[@"panelAssets"];
        if(configured && ![configured isKindOfClass:NSString.class])throw std::runtime_error("panelAssets must be a path");
        char legacy[PATH_MAX];
        fs::path directory=configured?fs::path(mak4_asset_path([configured UTF8String],legacy,sizeof legacy)):root/"assets/panel";
        if(configured && directory.is_relative())directory=root/directory;
        if(!configured && !fs::is_regular_file(directory/"pieces.tsv"))
            directory=fs::canonical(sourceLibrary).parent_path().parent_path()/"assets/panel";
        NSMutableDictionary<NSString *,NSData *> *pieces=[NSMutableDictionary new];
        CC_SHA256_CTX fingerprint;CC_SHA256_Init(&fingerprint);
        // The theme's solid/ override holds the opaque panel twin (panel-background.hpp), so it
        // is cached beside the translucent pieces under the same key it has in the theme.
        auto load=[&](const fs::path &from,NSString *prefix){
            NSArray<NSString *> *group=[[NSFileManager.defaultManager contentsOfDirectoryAtPath:@(from.c_str()) error:nil] sortedArrayUsingSelector:@selector(compare:)];
            for(NSString *name in group){
                if(![name isEqual:@"pieces.tsv"] && ![name.pathExtension isEqual:@"png"])continue;
                NSString *key=[prefix stringByAppendingString:name];
                NSData *data=[NSData dataWithContentsOfFile:@((from/name.UTF8String).c_str())];
                if(!data)throw std::runtime_error("cannot read Oxygen panel piece");
                pieces[key]=data;NSData *label=[key dataUsingEncoding:NSUTF8StringEncoding];
                uint64_t length=label.length;CC_SHA256_Update(&fingerprint,&length,sizeof length);CC_SHA256_Update(&fingerprint,label.bytes,(CC_LONG)label.length);
                length=data.length;CC_SHA256_Update(&fingerprint,&length,sizeof length);CC_SHA256_Update(&fingerprint,data.bytes,(CC_LONG)data.length);
            }
        };
        load(directory,@"");load(directory/"solid",@"solid/");
        if(fs::is_directory(directory/"menu"))load(directory/"menu",@"menu/");
        if(!pieces[@"pieces.tsv"])throw std::runtime_error("missing Oxygen panel assets; run make assets");
        unsigned char digest[CC_SHA256_DIGEST_LENGTH];CC_SHA256_Final(digest,&fingerprint);
        char hex[65];for(unsigned i=0;i<sizeof digest;i++)snprintf(hex+i*2,3,"%02x",digest[i]);
        fs::path cached=fs::path(style)/(std::string("panel-")+hex);
        bool complete=true;
        for(NSString *name in pieces){
            NSData *present=[NSData dataWithContentsOfFile:@((cached/name.UTF8String).c_str())];
            if(![present isEqualToData:pieces[name]]){complete=false;break;}
        }
        if(!complete){
            std::string pattern=cached.string()+".retired.XXXXXX";
            std::vector<char> name(pattern.begin(),pattern.end());name.push_back(0);
            if(!mkdtemp(name.data()))throw std::runtime_error("cannot create panel artwork cache directory");
            fs::path temporary=name.data();
            try{
                for(NSString *piece in pieces){
                    fs::path file=temporary/piece.UTF8String;
                    fs::create_directories(file.parent_path());
                    if(![pieces[piece] writeToFile:@(file.c_str()) atomically:YES])
                        throw std::runtime_error("cannot cache Oxygen panel piece");
                }
                if(cache_publish(temporary.c_str(),cached.c_str())<0)
                    throw fs::filesystem_error("publish panel artwork",temporary,cached,
                        std::error_code(errno,std::generic_category()));
            }catch(...){
                std::error_code ignored;fs::remove_all(temporary,ignored);throw;
            }
        }
        config[@"panelAssets"]=@(cached.c_str());
    }
    NSData *encoded=[NSJSONSerialization dataWithJSONObject:config options:NSJSONWritingPrettyPrinted error:nil];
    if(!encoded || ![encoded writeToFile:@(target.c_str()) atomically:YES])throw std::runtime_error("cannot write bar configuration");
}
#ifndef MAK4_STATUS_CAPABILITY
// MAK4_MENU_EXCLUDE: comma-separated bundle identifiers that are never injected.
static bool excluded(NSRunningApplication *app){
    static NSSet *list=[NSSet setWithArray:[@(getenv("MAK4_MENU_EXCLUDE") ?: "") componentsSeparatedByString:@","]];
    return app.bundleIdentifier && [list containsObject:app.bundleIdentifier];
}
static bool eligible(NSRunningApplication *app) {
    if(excluded(app))return false;
    bool policy=app.activationPolicy==NSApplicationActivationPolicyRegular;
#ifdef MAK4_MENU_INCLUDE_ACCESSORY
    policy=policy || app.activationPolicy==NSApplicationActivationPolicyAccessory;
#endif
    return !app.terminated && app.processIdentifier != getpid() && policy;
}
// Whether this process already took the runtime (its record names its birth).
static bool loaded(pid_t pid) {
    mak4_owner owner;
    return mak4_owner_read(stateDirectory.c_str(),runtimeName,pid,&owner)==MAK4_OWNER_LOADED;
}
#endif
// Whether the owner quit: a terminated app closes its ports before it exits,
// so a failed command waits up to a second for the exit.
static bool ownerExited(pid_t pid) {
    return mak4_owner_wait_exit(pid);
}
#ifdef MAK4_STATUS_CAPABILITY
static constexpr int accessibility=0;
#else
static constexpr int accessibility=1;
#endif
// Prints the pass for a command the runtime did not complete; false fails it.
static bool unsent(mak4_owner &owner, const char *name, const std::string &command, bool unloaded, const char *why) {
    switch (mak4_owner_unsent(&owner,command.c_str(),unloaded,accessibility)) {
    case MAK4_OWNER_NATIVE: printf("%s [%d]: PASS: already using native menu titles.\n",name,owner.pid); return true;
    case MAK4_OWNER_GONE: printf("%s [%d]: PASS: exited before the runtime command.\n",name,owner.pid); return true;
    case MAK4_OWNER_AX: printf("%s [%d]: PASS: native menu actions available through accessibility; runtime unavailable: %s\n",name,owner.pid,why); return true;
    default: return false;
    }
}
static bool apply(pid_t pid, const char *name, const std::string &command) {
    mak4_owner owner;
    mak4_owner_read(stateDirectory.c_str(),runtimeName,pid,&owner);
    try {
        if (!owner.birth && owner.state != MAK4_OWNER_EXITED) throw std::runtime_error("cannot identify menu-owner process");
        if (owner.state == MAK4_OWNER_EXITED && unsent(owner,name,command,false,"")) return true;
        auto record=stateDirectory+"/"+std::to_string(pid)+".loaded";
        auto selected=library;
        if (command != "set" && command != "inspect" && *owner.runtime) selected=owner.runtime;
        std::string reply;
#ifdef MAK4_STATUS_CAPABILITY
        if(command=="set"){
            NSString *service=@"org.mak4.panel.status-control";
            const char *channel=getenv("MAK4_PANEL_CHANNEL");
            if(channel && *channel)service=[service stringByAppendingFormat:@".%s",channel];
            auto offered=mak4_status_offer(pid,service.UTF8String,^int(mach_port_t port,task_t task,int *owned){
                try{
                    std::string result=injection::runWithRight(pid,selected,"remote-capability",std::to_string(port),extension,MAK4_MENU_ENTRY,task,port,owned);
                    if(result.rfind("PASS:",0)==0)return 1;
                    fprintf(stderr,"%s [%d]: %s",name,pid,result.c_str());return 0;
                }
                catch(const std::exception &error){fprintf(stderr,"%s [%d]: status capability: %s\n",name,pid,error.what());return *owned?-1:0;}
            });
            if(offered!=KERN_SUCCESS && offered!=BOOTSTRAP_UNKNOWN_SERVICE)fprintf(stderr,"%s [%d]: status capability offer: %s (%d)\n",name,pid,mach_error_string(offered),offered);
        }
#endif
        if(!sendControl(selected,pid,command,command=="set"?style:"",reply)){
            if(command=="restore" && owner.state!=MAK4_OWNER_LOADED && unsent(owner,name,command,false,""))
                return true;
            if(command=="set" || command=="inspect"){
                // Loading and the command are separate: a completed dlopen can
                // register its endpoint even when worker-exit verification fails.
                std::string loadError;
                try { injection::run(pid,selected,"","",extension,"",""); }
                catch(const std::exception &error){loadError=error.what();}
                if(!sendControl(selected,pid,command,command=="set"?style:"",reply)){
                    if(!loadError.empty())throw std::runtime_error(loadError);
                    // Restricted owners can refuse a local message port. Keep the
                    // existing native API path for them and for older runtimes.
                    reply=injection::run(pid,selected,command,command=="set"?style:"",extension,"",MAK4_MENU_ENTRY);
                }
            }else{
                // RTLD_NOLOAD never loads a library solely to report inactive state.
                reply=injection::run(pid,selected,command,"","","",MAK4_MENU_ENTRY,command=="refresh");
            }
        }
        bool success=reply.rfind("PASS:", 0) == 0;
        if (success && (command == "set" || command == "verify")) {
            if(mak4_owner_write(stateDirectory.c_str(),&owner,selected.c_str())<0)
                throw std::runtime_error(std::string("cannot record menu owner: ")+strerror(errno));
        } else if (success && command == "restore") fs::remove(record);
        printf("%s [%d]: %s", name, pid, reply.c_str()); fflush(stdout);
        return success;
    } catch (const std::exception &error) {
        // A recorded owner whose NOLOAD finds no runtime holds an older or
        // foreign library than the record names; its titles are native.
        bool unloaded=std::string(error.what()).rfind("runtime unavailable:",0)==0;
        if (unsent(owner,name,command,unloaded,error.what())) return true;
        // An owner that quit meanwhile, such as a relaunched Finder, needs nothing;
        // the watcher loads its successor.
        if (ownerExited(pid)) {
            printf("%s [%d]: PASS: exited before the runtime command.\n", name, pid); return true;
        }
        fprintf(stderr,"%s [%d]: %s\n",name,pid,error.what()); return false;
    }
}
#ifndef MAK4_STATUS_CAPABILITY
@interface MAK4MenuOwnerWatcher : NSObject {
    struct mak4_owner_set _seen;
}
- (void)start;
@end
@implementation MAK4MenuOwnerWatcher
- (void)addApplication:(NSRunningApplication *)app initial:(BOOL)initial {
    if (!eligible(app)) return;
    pid_t pid=app.processIdentifier;
    int added=mak4_owner_set_seen(&_seen,pid);
    if(added<0)err(1,"menu owner set");
    if (added && !(initial && getenv("MAK4_MENU_INITIALIZED") && loaded(pid))) {
        NSString *name=app.localizedName ?: @"App";
        dispatch_async(workQueue,^{ @autoreleasepool { apply(pid,name.UTF8String,"set"); } });
    }
}
- (void)launched:(NSNotification *)note {
    [self addApplication:note.userInfo[NSWorkspaceApplicationKey] initial:NO];
}
- (void)terminated:(NSNotification *)note {
    pid_t pid=[note.userInfo[NSWorkspaceApplicationKey] processIdentifier];
    if (!mak4_owner_set_remove(&_seen,pid)) return;
    dispatch_async(workQueue,^{ injection::forget(pid); fs::remove(stateDirectory+"/"+std::to_string(pid)+".loaded"); });
}
- (void)start {
    NSNotificationCenter *center=NSWorkspace.sharedWorkspace.notificationCenter;
    [center addObserver:self selector:@selector(launched:) name:NSWorkspaceDidLaunchApplicationNotification object:nil];
    [center addObserver:self selector:@selector(terminated:) name:NSWorkspaceDidTerminateApplicationNotification object:nil];
    for (NSRunningApplication *app in NSWorkspace.sharedWorkspace.runningApplications)
        [self addApplication:app initial:YES];
}
- (void)dealloc {
    [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:self];
    mak4_owner_set_clear(&_seen);
}
@end
#endif
int main(int argc,char **argv) { @autoreleasepool {
    if(argc<3) {
#ifdef MAK4_MENU_SUPPORT_REFRESH
        fprintf(stderr,"usage: %s ROOT on|off|status|refresh|inspect (--pid PID | --pids PID... | APP...)\n",runtimeName);
#else
        fprintf(stderr,"usage: %s ROOT on|off|status|watch [--pid PID | --pids PID... | APP...]\n",runtimeName);
#endif
        return 2;
    }
    try {
        std::string verb=argv[2];
        bool supported=verb=="on" || verb=="off" || verb=="status" || verb=="watch";
#ifdef MAK4_MENU_SUPPORT_REFRESH
        supported=verb=="on" || verb=="off" || verb=="status" || verb=="refresh" || verb=="inspect";
        if(argc<4)throw std::runtime_error("an explicit status owner is required");
#endif
        if(!supported) throw std::runtime_error("unknown command");
        std::string state=std::string(NSTemporaryDirectory().UTF8String)+"mak4/"+MAK4_MENU_STATE;
        stateDirectory=state;
        fs::create_directories(state);
        std::string source=std::string(argv[1])+"/build/"+runtimeName+".dylib";
        @autoreleasepool {
            NSData *data=[NSData dataWithContentsOfFile:[NSString stringWithUTF8String:source.c_str()]];
            if(!data) throw std::runtime_error(std::string(runtimeName)+".dylib is missing; run make");
            unsigned char digest[CC_SHA256_DIGEST_LENGTH]; CC_SHA256(data.bytes,(CC_LONG)data.length,digest);
            char hex[65]; for(unsigned i=0;i<sizeof digest;i++) snprintf(hex+i*2,3,"%02x",digest[i]);
            library=state+"/"+runtimeName+"-"+hex+".dylib";
            if(!fs::exists(library)) fs::copy_file(source,library);
            if(verb=="on" || verb=="watch" || verb=="inspect") {
                if(verb!="inspect"){
                    style=state;
                    copyStyle(argv[1],source);
                }
                char *token=sandbox_extension_issue_file("com.apple.app-sandbox.read",state.c_str(),0);
                if(!token) throw std::runtime_error("cannot issue sandbox read extension");
                extension=token; free(token);
            }
        }
        std::string command=verb=="on"?"set":verb=="off"?"restore":verb=="refresh"?"refresh":verb=="inspect"?"inspect":"verify";
#ifndef MAK4_STATUS_CAPABILITY
        if(verb=="watch") {
            if(argc!=3) throw std::runtime_error("watch observes all regular GUI app launches; no app arguments");
            workQueue=dispatch_queue_create("org.mak4.menu-titles",dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,QOS_CLASS_UTILITY,0));
            __attribute__((objc_precise_lifetime)) MAK4MenuOwnerWatcher *watcher=[MAK4MenuOwnerWatcher new];
            [watcher start];
            puts("Watching menu owners; no idle polling. Stop this watcher before turning titles off."); fflush(stdout);
            CFRunLoopPerformBlock(CFRunLoopGetCurrent(),kCFRunLoopCommonModes,^{mak4_panel_ready();});
            [NSRunLoop.currentRunLoop run]; return 0;
        }
#endif
        if(argc>=4 && (!strcmp(argv[3],"--pids") || !strcmp(argv[3],"--pid"))) {
            if(!strcmp(argv[3],"--pid") && argc!=5)throw std::runtime_error("one PID is required");
            int failed=mak4_owner_batch(argc-4,argv+4,^int(int pid){@autoreleasepool{
                return apply(pid,"App",command)?1:0;
            }});
            if(failed<0)throw std::runtime_error("invalid PID list");
            return failed?1:0;
        }
#ifdef MAK4_STATUS_CAPABILITY
        throw std::runtime_error("status runtime requires --pid or --pids");
#else
        // Each app is its own process and channel: apply to all of them at once (the loader's task
        // table is mutex-guarded), so the whole step takes about as long as the slowest app.
        NSMutableArray<NSRunningApplication *> *targets=[NSMutableArray new];
        for(NSRunningApplication *app in NSWorkspace.sharedWorkspace.runningApplications) {
            if(!eligible(app)) continue;
            bool matches=argc==3;
            for(int i=3;i<argc;i++) { NSString *name=[NSString stringWithUTF8String:argv[i]]; if([app.localizedName isEqualToString:name] || [app.executableURL.lastPathComponent isEqualToString:name]) matches=true; }
            if(matches) [targets addObject:app];
        }
        unsigned count=(unsigned)targets.count;
        std::atomic<unsigned> failures{0};auto *failed=&failures; // blocks capture the pointer
        dispatch_apply(targets.count,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^(size_t i){ @autoreleasepool {
            NSRunningApplication *app=targets[i];
            if(!apply(app.processIdentifier,app.localizedName.UTF8String ?: "App",command)) ++*failed;
        } });
        if(!count) throw std::runtime_error("no matching menu owners");
        printf("%u apps checked, %u unavailable.\n",count,failures.load()); return failures.load()?1:0;
#endif
    } catch(const std::exception &error) { fprintf(stderr,"%s: %s\n",runtimeName,error.what()); return 1; }
} }
