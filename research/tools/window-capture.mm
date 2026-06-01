// Captures ONE window owned by the given pid (its own backing only, no other
// screen content) to a PNG. Used for our own panel windows.
#import <AppKit/AppKit.h>
int main(int argc,char **argv){@autoreleasepool{
 // Optional X Y W H: a pixel crop of the window image.
 if(argc!=4 && argc!=8){fputs("usage: window-capture PID LAYER OUTPUT.png [X Y W H]\n",stderr);return 2;}
 int pid=atoi(argv[1]),layer=atoi(argv[2]);
 NSArray *list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,kCGNullWindowID));
 for(NSDictionary *w in list){
  if([w[(id)kCGWindowOwnerPID] intValue]!=pid || [w[(id)kCGWindowLayer] intValue]!=layer)continue;
  CGImageRef image=CGWindowListCreateImage(CGRectNull,kCGWindowListOptionIncludingWindow,[w[(id)kCGWindowNumber] unsignedIntValue],kCGWindowImageBoundsIgnoreFraming|kCGWindowImageBestResolution);
  if(!image)return 1;
  if(argc==8){CGImageRef part=CGImageCreateWithImageInRect(image,CGRectMake(atof(argv[4]),atof(argv[5]),atof(argv[6]),atof(argv[7])));CGImageRelease(image);image=part;if(!image)return 1;}
  NSBitmapImageRep *rep=[[NSBitmapImageRep alloc] initWithCGImage:image];CGImageRelease(image);
  return [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(argv[3]) atomically:YES]?0:1;
 }
 fputs("window not found\n",stderr);return 1;
}}
