// Read-only: lists AppKit/SkyLight-linked Objective-C classes and methods whose
// names contain every given substring (case-insensitive). Calls nothing found.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
int main(int argc,char **argv){@autoreleasepool{
 [NSApplication sharedApplication];
 unsigned count=0;Class *classes=objc_copyClassList(&count);
 auto matches=[&](NSString *s){for(int i=1;i<argc;i++)if([s rangeOfString:@(argv[i]) options:NSCaseInsensitiveSearch].location==NSNotFound)return false;return true;};
 for(unsigned i=0;i<count;i++){
  NSString *name=@(class_getName(classes[i]));
  for(int meta=0;meta<2;meta++){
   unsigned n=0;Method *methods=class_copyMethodList(meta?object_getClass(classes[i]):classes[i],&n);
   for(unsigned j=0;j<n;j++){NSString *sel=NSStringFromSelector(method_getName(methods[j]));
    if(matches(sel) || matches([name stringByAppendingString:sel]))printf("%c[%s %s] %s\n",meta?'+':'-',name.UTF8String,sel.UTF8String,method_getTypeEncoding(methods[j]));}
   free(methods);
  }
 }
 free(classes);
}}
