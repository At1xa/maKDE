// Query native hit targets on either side of an undrawn source's input inset.
#import <AppKit/AppKit.h>
#include "../../src/menubar/remote-surface.hpp"
#include "../../src/menubar/server-height.hpp"
#include <sstream>

extern "C" __attribute__((visibility("default"))) const char *
mak4_hidden_mirror_call(const char *, const char *)
{
 static thread_local std::string reply;
 auto *out=&reply;
 dispatch_sync(dispatch_get_main_queue(),^{@autoreleasepool{
  using Create=void *(*)(CGRect);
  using Set=int (*)(int,int,void *);
  using Find=int (*)(int,int,int,int,const CGPoint *,CGPoint *,int *,int *);
  using Connection=int (*)();
  auto create=(Create)dlsym(RTLD_DEFAULT,"CGRegionCreateWithRect");
  auto set=(Set)dlsym(RTLD_DEFAULT,"SLSSetWindowEventShape");
  auto find=(Find)dlsym(RTLD_DEFAULT,"SLSFindWindowAndOwner");
  auto connection=(Connection)dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
  if(!create || !set || !find || !connection || !serverHeight::admittedImage((void *)find)){
   *out="ERROR: input-shape probe requires the admitted SkyLight build.\n";return;
  }
  NSRect screen=NSScreen.mainScreen.frame;
  if(NSIsEmptyRect(screen)){*out="ERROR: no desktop screen.\n";return;}
  NSRect frame=NSMakeRect(NSMidX(screen)-60,NSMidY(screen)-20,120,40);
  NSWindow *catcher=[[NSWindow alloc] initWithContentRect:frame styleMask:0 backing:NSBackingStoreBuffered defer:NO];
  NSWindow *source=[[NSWindow alloc] initWithContentRect:NSMakeRect(-20000,-20000,120,40) styleMask:0 backing:NSBackingStoreBuffered defer:NO];
  catcher.releasedWhenClosed=source.releasedWhenClosed=NO;
  catcher.hasShadow=source.hasShadow=NO;
  catcher.level=NSStatusWindowLevel+1;source.level=NSStatusWindowLevel+2;
  uint32_t context=remoteSurface::context(source);
  if(!context || !remoteSurface::suppress(source)){
   [source close];[catcher close];*out="ERROR: source suppression or context failed.\n";return;
  }
  [source setFrame:frame display:NO];[catcher orderFrontRegardless];[source orderFrontRegardless];
  auto pump=^{[NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.05]];};
  pump();
  std::ostringstream result;bool success=true;
  const void *number=(const void *)(uintptr_t)source.windowNumber;
  CFArrayRef numbers=CFArrayCreate(nullptr,&number,1,nullptr);
  CFArrayRef description=CGWindowListCreateDescriptionFromArray(numbers);CFRelease(numbers);
  NSArray *windows=(__bridge NSArray *)description;
  double alpha=[windows.firstObject[(id)kCGWindowAlpha] doubleValue];
  result<<"Client window-list alpha="<<alpha<<"; effective system alpha is checked by input-status\n";
  if(description)CFRelease(description);
  auto query=[&](const char *name,double x,int want){
   NSPoint cocoa=[source convertPointToScreen:NSMakePoint(x,20)];
   CGPoint point=CGPointMake(cocoa.x,NSMaxY(NSScreen.screens.firstObject.frame)-cocoa.y),local{};
   int window=0,owner=0,error=find(connection(),0,1,0,&point,&local,&window,&owner);
   bool ok=!error && window==want;
   success &= ok;
   result<<(ok?"PASS: ":"FAIL: ")<<name<<" -> "<<window<<" (want "<<want<<", error "<<error<<")\n";
  };
  query("unshaped interior",60,(int)source.windowNumber);
  void *region=create(CGRectMake(20,0,80,40));
  int error=set(connection(),(int)source.windowNumber,region);CFRelease(region);pump();
  if(error){success=false;result<<"FAIL: event shape returned "<<error<<"\n";}
  query("excluded leading inset",10,(int)catcher.windowNumber);
  query("event-region interior",60,(int)source.windowNumber);
  bool unchanged=NSEqualRects(source.frame,frame);
  success &= unchanged;
  result<<(unchanged?"PASS: ":"FAIL: ")<<"input shape preserves the source frame\n";
  [source close];[catcher close];
  *out=(success?"PASS: native input shape.\n":"FAIL: native input shape.\n")+result.str();
 }});
 return reply.c_str();
}
