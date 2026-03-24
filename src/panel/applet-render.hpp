#pragma once
#import "preview.hpp"
#include "../menubar/panel-image.hpp"
#include "../menubar/panel-geometry.hpp"
#include "../dock/frame.hpp"
// Offscreen artwork check. No window is ordered front, no app is activated and
// no native UI/service is disabled. The result retains Oxygen's transparency.
inline void renderTaskApplet(NSString *root,NSString *output,int height){
    need(height>=20 && height<=256,"Task render height must be 20..256 points");
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    MAK4DockItems *model=[MAK4DockItems new];[model refresh];
    MAK4PanelPreview *view=[[MAK4PanelPreview alloc] initWithRoot:root model:model];
    view.renderingScale=2;
    view.frame=NSMakeRect(0,0,800,height);
    int width=(int)std::ceil(view.intrinsicContentSize.width);
    need(width>0 && width<=8192,"Task snapshot is too wide");
    NSWindow *window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,width,height) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];
    window.releasedWhenClosed=NO;window.contentView=view;[view layoutSubtreeIfNeeded];
    need(view.contentFits,"Task and clock allocation overflow");
    const int scale=2;
    oxygenPanel::Owned<CGContextRef,CGContextRelease> context(oxygenPanel::context(width*scale,height*scale));
    CGContextScaleCTM(context,scale,scale);
    NSGraphicsContext *graphics=[NSGraphicsContext graphicsContextWithCGContext:context flipped:NO];
    [view displayRectIgnoringOpacity:view.bounds inContext:graphics];
    oxygenPanel::Owned<CGImageRef,CGImageRelease> rendered(CGBitmapContextCreateImage(context));
    oxygenPanel::save(rendered,output.fileSystemRepresentation);[window close];menuPanel::clear();
}
