#pragma once
#include "native-geometry.hpp"
#include <CoreFoundation/CoreFoundation.h>
#include <set>

namespace dockCompatibility {
// Dock 0x100064658 returns enabled=1 and allUserSpaces.count. That collection
// concatenates each display's user spaces (0x100287acc / 0x1001d5364), excluding
// FullscreenSpace and TileSpace (their userSpace getters return false).
// WindowServer's managed-display snapshot exposes ordinary desktops as type 0.
inline bool workspaceCount(CFArrayRef displays,int32_t &count){
 count=0;
 if(!displays || CFGetTypeID(displays)!=CFArrayGetTypeID() || !CFArrayGetCount(displays))return false;
 std::set<int64_t> identities;
 for(CFIndex i=0;i<CFArrayGetCount(displays);++i){
  auto display=(CFDictionaryRef)CFArrayGetValueAtIndex(displays,i);
  if(!display || CFGetTypeID(display)!=CFDictionaryGetTypeID())return false;
  auto spaces=(CFArrayRef)CFDictionaryGetValue(display,CFSTR("Spaces"));
  if(!spaces || CFGetTypeID(spaces)!=CFArrayGetTypeID() || !CFArrayGetCount(spaces))return false;
  for(CFIndex j=0;j<CFArrayGetCount(spaces);++j){
   auto space=(CFDictionaryRef)CFArrayGetValueAtIndex(spaces,j);
   if(!space || CFGetTypeID(space)!=CFDictionaryGetTypeID())return false;
   auto type=(CFNumberRef)CFDictionaryGetValue(space,CFSTR("type"));
   auto identifier=(CFNumberRef)CFDictionaryGetValue(space,CFSTR("id64"));
   int64_t kind=-1,id=0;
   if(!type || CFGetTypeID(type)!=CFNumberGetTypeID() || !CFNumberGetValue(type,kCFNumberSInt64Type,&kind) || kind<0 ||
      !identifier || CFGetTypeID(identifier)!=CFNumberGetTypeID() || !CFNumberGetValue(identifier,kCFNumberSInt64Type,&id) || id<=0)return false;
   if(kind!=0)continue;
   // A duplicate desktop is an unsupported snapshot, not a second workspace.
   if(!identities.insert(id).second || identities.size()>INT32_MAX)return false;
  }
 }
 if(identities.empty())return false;
 count=(int32_t)identities.size();return true;
}
inline bool readWorkspaceCount(int32_t &count){
 using Copy=CFArrayRef(*)(uint32_t);using Connection=uint32_t(*)();
 static Copy copy=[]()->Copy{void *p=dlsym(RTLD_DEFAULT,"SLSCopyManagedDisplaySpaces");return geometryImage(p)?reinterpret_cast<Copy>(p):nullptr;}();
 static Connection connection=[]()->Connection{void *p=dlsym(RTLD_DEFAULT,"SLSMainConnectionID");return geometryImage(p)?reinterpret_cast<Connection>(p):nullptr;}();
 count=0;if(!copy || !connection)return false;
 (void)CGMainDisplayID();auto cid=connection();if(!cid)return false;
 CFArrayRef displays=copy(cid);bool valid=workspaceCount(displays,count);
 if(displays)CFRelease(displays);return valid;
}
}
