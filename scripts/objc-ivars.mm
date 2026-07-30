// Read-only: instance variable names/types of the given classes (and superclasses).
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
int main(int argc,char **argv){@autoreleasepool{
 [NSApplication sharedApplication];
 for(int i=1;i<argc;i++)for(Class c=objc_getClass(argv[i]);c && c!=NSObject.class;c=class_getSuperclass(c)){
  unsigned n=0;Ivar *ivars=class_copyIvarList(c,&n);
  for(unsigned j=0;j<n;j++)printf("%s %s %s +%td\n",class_getName(c),ivar_getName(ivars[j]),ivar_getTypeEncoding(ivars[j]),ivar_getOffset(ivars[j]));
  free(ivars);if(!strcmp(class_getName(c),"NSResponder")||!strcmp(class_getName(c),"NSView"))break;
 }
}}
