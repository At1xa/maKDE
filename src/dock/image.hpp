#pragma once
#include "../iconcache.hpp"
static Bytes pixels(CGImageRef image) {
  size_t w=CGImageGetWidth(image),h=CGImageGetHeight(image);
  need(w && h && w<=4096 && h<=4096,"Unsupported image dimensions");
  Bytes b(w*h*4);auto cs=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  auto c=CGBitmapContextCreate(b.data(),w,h,8,w*4,cs,kCGImageAlphaPremultipliedLast);
  CGColorSpaceRelease(cs);need(c,"Cannot create image context");
  CGContextDrawImage(c,CGRectMake(0,0,w,h),image);CGContextRelease(c);return b;
}
static bool equal(CGImageRef a,CGImageRef b) {
  return a&&b&&CGImageGetWidth(a)==CGImageGetWidth(b)&&CGImageGetHeight(a)==CGImageGetHeight(b)&&pixels(a)==pixels(b);
}
static CGImageRef fitted(CGImageRef input,CGImageRef original) {
  auto src=pixels(input),ref=pixels(original);
  auto sw=CGImageGetWidth(input),sh=CGImageGetHeight(input);
  auto w=CGImageGetWidth(original),h=CGImageGetHeight(original);
  auto sb=alphaBounds(src.data(),int(sw),int(sh),128),rb=alphaBounds(ref.data(),int(w),int(h),128);
  need(!CGRectIsNull(sb)&&!CGRectIsNull(rb),"Image must have a visible body (alpha >= 128)");
  double scale=std::min(rb.size.width/sb.size.width,rb.size.height/sb.size.height);
  double x=std::round(rb.origin.x+(rb.size.width-sb.size.width*scale)/2)-sb.origin.x*scale;
  double top=std::round(rb.origin.y+(rb.size.height-sb.size.height*scale)/2)-sb.origin.y*scale;
  auto cs=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  auto c=CGBitmapContextCreate(nullptr,w,h,8,w*4,cs,kCGImageAlphaPremultipliedLast);
  CGColorSpaceRelease(cs);need(c,"Cannot fit image");CGContextSetInterpolationQuality(c,kCGInterpolationHigh);
  CGContextDrawImage(c,CGRectMake(x,h-top-sh*scale,sw*scale,sh*scale),input);
  auto out=CGBitmapContextCreateImage(c);CGContextRelease(c);return out;
}
