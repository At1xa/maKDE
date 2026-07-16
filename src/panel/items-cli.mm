#import "dock-items.hpp"
#include "applet-render.hpp"
#include "preview.hpp"
#include "../menubar/surface-config.hpp"
#include <cstdio>
int main(int argc,char **argv){@autoreleasepool{
    if(argc==2 && !strcmp(argv[1],"status"))return panelHostStatus();
    if(argc==3 && !strcmp(argv[1],"snapshot"))return panelHostStatus(2,@(argv[2]));
    // Active CGDirectDisplayIDs for WindowServer's menu-bar height (server-height.hpp),
    // which cannot list displays from inside WindowServer.
    if(argc==2 && !strcmp(argv[1],"displays")){
        uint32_t count=0;CGDirectDisplayID ids[32];
        if(CGGetActiveDisplayList(32,ids,&count)!=kCGErrorSuccess || !count)return 1;
        for(uint32_t i=0;i<count;++i)printf(i?" %u":"%u",ids[i]);
        printf("\n");return 0;
    }
    // The menu-bar height WindowServer must use (server-height.hpp): Plasma's exclusive zone,
    // the attached panel's lower edge (updateExclusiveZone reserves thickness(), panelview.cpp:
    // 1543-1571). A window reaching a floating panel's gap docks it (panel-host updateTouching).
    // 0 for a bottom panel.
    if(argc==3 && !strcmp(argv[1],"reserve")){
        NSString *source=@(getenv("MAK4_MENU_CONFIG") ?: "config/panel.json");
        if(!source.isAbsolutePath)source=[@(argv[2]) stringByAppendingPathComponent:source];
        NSData *data=[NSData dataWithContentsOfFile:source];
        id parsed=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;
        if(![parsed isKindOfClass:NSDictionary.class] || !NSScreen.screens.count)return 1;
        if(menuSurface::panelConfig(parsed).location!=kdePanel::Location::Top){puts("0");return 0;}
        NSRect screen=NSScreen.screens[0].frame;
        NSMutableDictionary *attached=[parsed mutableCopy];attached[@"floating"]=@NO;
        auto panel=menuSurface::surface(attached,screen);
        printf("%ld\n",lround(NSMaxY(screen)-NSMinY(panel.frame)));return 0;
    }
    // The panel background as "R G B", 0-255 sRGB, for WindowServer's status-item
    // appearance on retired menu Spaces (server-menu-status.hpp).
    if(argc==3 && !strcmp(argv[1],"background")){
        NSString *source=@(getenv("MAK4_MENU_CONFIG") ?: "config/panel.json");
        if(!source.isAbsolutePath)source=[@(argv[2]) stringByAppendingPathComponent:source];
        NSData *data=[NSData dataWithContentsOfFile:source];
        id parsed=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;
        if(![parsed isKindOfClass:NSDictionary.class] || !menuSurface::validate(parsed).empty())return 1;
        NSColor *background=menuSurface::background(parsed);
        printf("%ld %ld %ld\n",lround(background.redComponent*255),lround(background.greenComponent*255),lround(background.blueComponent*255));return 0;
    }
    // KWin's Effect-blur settings for WindowServer's Kawase hook (server-kawase.mm):
    // "STRENGTH SATURATION NOISE", strength 0 when the blur is off.
    if(argc==3 && !strcmp(argv[1],"blur")){
        NSString *source=@(getenv("MAK4_MENU_CONFIG") ?: "config/panel.json");
        if(!source.isAbsolutePath)source=[@(argv[2]) stringByAppendingPathComponent:source];
        NSData *data=[NSData dataWithContentsOfFile:source];
        id parsed=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;
        if(![parsed isKindOfClass:NSDictionary.class] || !menuSurface::validate(parsed).empty())return 1;
        auto blur=menuSurface::blurSettings(parsed);
        printf("%d %d %d\n",blur.strength,blur.saturation,blur.noise);return 0;
    }
    if(argc==3 && !strcmp(argv[1],"size")){
        NSString *source=@(getenv("MAK4_MENU_CONFIG") ?: "config/panel.json");
        if(!source.isAbsolutePath)source=[@(argv[2]) stringByAppendingPathComponent:source];
        NSData *data=[NSData dataWithContentsOfFile:source];
        id parsed=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;
        if(![parsed isKindOfClass:NSDictionary.class])return 1;
        printf("%ld\n",(long)[parsed[@"thickness"] integerValue]);return 0;
    }
    if(argc==5 && !strcmp(argv[1],"configure")){
        char *end=nullptr;long height=strtol(argv[4],&end,10);
        if(!*argv[4] || *end || height<20 || height>256)return 2;
        NSString *source=@(getenv("MAK4_MENU_CONFIG") ?: "config/panel.json");
        if(!source.isAbsolutePath)source=[@(argv[2]) stringByAppendingPathComponent:source];
        NSData *data=[NSData dataWithContentsOfFile:source];
        id parsed=data?[NSJSONSerialization JSONObjectWithData:data options:NSJSONReadingMutableContainers error:nil]:nil;
        if(![parsed isKindOfClass:NSMutableDictionary.class])return 1;
        parsed[@"thickness"]=@(height);
        NSData *output=[NSJSONSerialization dataWithJSONObject:parsed options:NSJSONWritingPrettyPrinted error:nil];
        return output && [output writeToFile:@(argv[3]) atomically:YES]?0:1;
    }
    if(argc>=2 && (!strcmp(argv[1],"preview") || !strcmp(argv[1],"component-preview"))){
        if(argc<3 || argc>5){fputs("usage: panel-items preview ROOT [HEIGHT] [SECONDS]\n",stderr);return 2;}
        char *end=nullptr;long height=argc>=4?strtol(argv[3],&end,10):24;
        if(height<20 || height>256 || (argc>=4 && (!*argv[3] || *end))){fputs("Invalid height\n",stderr);return 2;}
        double duration=0;if(argc==5){duration=strtod(argv[4],&end);if(!*argv[4] || *end || !std::isfinite(duration) || duration<=0){fputs("Invalid duration\n",stderr);return 2;}}
        try{return !strcmp(argv[1],"component-preview")?runPanelPreview([NSString stringWithUTF8String:argv[2]],(int)height,duration):runIntegratedPanel([NSString stringWithUTF8String:argv[2]],duration,(int)height);}
        catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}
    }
    if((argc==3 || argc==4) && !strcmp(argv[1],"panel")){
        char *end=nullptr;double duration=argc==4?strtod(argv[3],&end):0;
        if(argc==4 && (!*argv[3] || *end || !std::isfinite(duration) || duration<=0)){fputs("Invalid duration\n",stderr);return 2;}
        try{return runIntegratedPanel([NSString stringWithUTF8String:argv[2]],duration);}
        catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}
    }
    if(argc>=2 && !strcmp(argv[1],"render")){
        if(argc<4 || argc>5){fputs("usage: panel-items render ROOT OUTPUT [HEIGHT]\n",stderr);return 2;}
        char *end=nullptr;long height=argc==5?strtol(argv[4],&end,10):24;
        if(height<20 || height>256 || (argc==5 && (!*argv[4] || *end))){fputs("Invalid height\n",stderr);return 2;}
        try{renderTaskApplet([NSString stringWithUTF8String:argv[2]],[NSString stringWithUTF8String:argv[3]],(int)height);return 0;}
        catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}
    }
    bool action=argc>=2 && (!strcmp(argv[1],"open") || !strcmp(argv[1],"reveal"));
    if(argc<2 || argc>3 || (strcmp(argv[1],"list") && strcmp(argv[1],"watch") && !action) || (action?argc!=3:argc!=2)){
        fputs("usage: panel-items list | watch | open ITEM_ID | reveal ITEM_ID | render ROOT OUTPUT [HEIGHT] | preview ROOT [HEIGHT] [SECONDS] | panel ROOT [SECONDS]\n",stderr);return 2;
    }
    MAK4DockItems *model=[MAK4DockItems new];
    auto output=^(NSArray *items,NSUInteger revision){
        NSData *data=[NSJSONSerialization dataWithJSONObject:@{@"revision":@(revision),@"items":items} options:NSJSONWritingSortedKeys error:nil];
        fwrite(data.bytes,1,data.length,stdout);fputc('\n',stdout);fflush(stdout);
    };
    if(!strcmp(argv[1],"watch")){model.changed=output;[model start];[NSRunLoop.mainRunLoop run];}
    else {
        [model refresh];
        if(!strcmp(argv[1],"list"))output(model.items,model.revision);
        else {
            __block BOOL done=NO;__block int result=0;
            [model performAction:!strcmp(argv[1],"reveal")?MAK4DockActionReveal:MAK4DockActionOpen item:[NSString stringWithUTF8String:argv[2]] completion:^(NSError *error){if(error){fprintf(stderr,"%s\n",error.localizedDescription.UTF8String);result=1;}done=YES;}];
            while(!done)[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
            return result;
        }
    }
    [model stop];return 0;
}}
