#!/usr/bin/env bash
# Stops Apple's Dock for SECONDS (default 20), records what the session does without
# it, then restores it. The restore runs from an EXIT trap, so errors and Ctrl-C
# still bring the Dock back. Manual restore if needed:
#   launchctl bootstrap gui/$(id -u) /System/Library/LaunchAgents/com.apple.Dock.plist
set -u
seconds=${1:-20}
domain="gui/$(id -u)"
plist=/System/Library/LaunchAgents/com.apple.Dock.plist
here="$(cd "$(dirname "$0")" && pwd)"
out="$here/../local/dock-stop-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$out"
lister="$out/windows"
cat >"$out/windows.mm" <<'EOF'
#import <AppKit/AppKit.h>
int main(){@autoreleasepool{
 NSArray *l=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionAll,kCGNullWindowID));
 for(NSDictionary *w in l){NSString *o=w[@"kCGWindowOwnerName"];
  if(![o isEqual:@"Dock"] && ![o isEqual:@"WallpaperAgent"] && ![o isEqual:@"Window Server"] && ![o hasPrefix:@"panel-items"] && ![o hasPrefix:@"mak4-wallpaper"] && ![o isEqual:@"wallpaper"])continue;
  CGRect r;CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)w[@"kCGWindowBounds"],&r);
  printf("%s layer=%d onscreen=%d alpha=%.2f %s name=%s\n",o.UTF8String,[w[@"kCGWindowLayer"] intValue],[w[@"kCGWindowIsOnscreen"] boolValue],[w[@"kCGWindowAlpha"] doubleValue],NSStringFromRect(NSRectFromCGRect(r)).UTF8String,[w[@"kCGWindowName"] ?: @"" UTF8String]);}
 printf("frontmost=%s\n",NSWorkspace.sharedWorkspace.frontmostApplication.bundleIdentifier.UTF8String ?: "?");
}}
EOF
c++ -fobjc-arc "$out/windows.mm" -framework AppKit -o "$lister" || exit 1
snapshot() { # LABEL
  {
    echo "== $1 $(date +%T)"
    launchctl print "$domain/com.apple.Dock.agent" 2>&1 | grep -E "^\s+(state|pid) =" || echo "Dock job: not loaded"
    pgrep -l -x Dock || echo "Dock process: none"
    pgrep -l WallpaperAgent || echo "WallpaperAgent: none"
    "$lister" | sort | uniq -c
    mak4 panel status 2>&1 | head -2
    for name in com.apple.dock.server com.apple.dock.spaces com.apple.dock.fullscreen; do
      launchctl print "$domain/com.apple.Dock.agent" >/dev/null 2>&1 && echo "$name: owned by Dock job" || echo "$name: no job"
    done
  } >>"$out/log.txt" 2>&1
}
restore() {
  if ! launchctl print "$domain/com.apple.Dock.agent" >/dev/null 2>&1; then
    launchctl bootstrap "$domain" "$plist" >>"$out/log.txt" 2>&1
  fi
  launchctl kickstart "$domain/com.apple.Dock.agent" >>"$out/log.txt" 2>&1
  sleep 3
  snapshot "after-restore"
  echo "Log: $out/log.txt"
}
snapshot "before"
trap restore EXIT
launchctl bootout "$domain/com.apple.Dock.agent" >>"$out/log.txt" 2>&1 || { echo "bootout failed (see log)"; exit 1; }
sleep 3
snapshot "dock-stopped-3s"
sleep $((seconds > 13 ? seconds - 13 : 1))
snapshot "dock-stopped-late"
