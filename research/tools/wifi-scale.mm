// Read-only comparison of the native helper and mak4's existing KDE scale.
#import <Foundation/Foundation.h>
#import <CoreWLAN/CoreWLAN.h>
#import <objc/message.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <cstring>
#include "../../src/menubar/wifi-events.hpp"

int main() { @autoreleasepool {
  const char *path="/System/Library/PrivateFrameworks/CoreWLANKit.framework/Versions/A/CoreWLANKit";
  if(!dlopen(path,RTLD_NOW))return 1;
  SEL maximum=sel_registerName("maximumNumberOfBars"), bars=sel_registerName("barsForRSSI:");
  Method m=class_getClassMethod(CWNetwork.class,maximum), b=class_getClassMethod(CWNetwork.class,bars);
  // Refuse a changed ABI instead of inferring it from the selector's name.
  if(!m || !b || strcmp(method_getTypeEncoding(m),"i16@0:8") || strcmp(method_getTypeEncoding(b),"i20@0:8i16"))return 2;
  NSMutableArray *samples=[NSMutableArray array];
  for(int rssi : {-100,-85,-84,-70,-69,-68,-56,-35}) {
    int native=((int(*)(id,SEL,int))objc_msgSend)(CWNetwork.class,bars,rssi);
    [samples addObject:@{@"rssi":@(rssi),@"nativeBars":@(native),@"kdeQuarter":@(wifi::level(rssi))}];
  }
  NSDictionary *result=@{@"os":NSProcessInfo.processInfo.operatingSystemVersionString,
    @"framework":@(path), @"maximumEncoding":@(method_getTypeEncoding(m)),@"barsEncoding":@(method_getTypeEncoding(b)),
    @"nativeMaximum":@(((int(*)(id,SEL))objc_msgSend)(CWNetwork.class,maximum)),@"samples":samples,
    @"limitation":@"Tests the CWNetwork mapping helper; does not establish the native status glyph's producer or event latency."};
  NSData *json=[NSJSONSerialization dataWithJSONObject:result options:NSJSONWritingPrettyPrinted|NSJSONWritingSortedKeys error:nil];
  if(!json)return 3;
  fwrite(json.bytes,1,json.length,stdout);putchar('\n');
} }
