#!/usr/bin/env luajit
local R = dofile('scripts/research.lua')
local data = R.read('build/probe/overview-contract-26B131/WindowManager-arm64e')
local function u32(p)
 local a,b,c,d=data:byte(p+1,p+4)
 assert(d, 'truncated image')
 return a+b*256+c*65536+d*16777216
end
local function s32(p) local n=u32(p);return n>=2147483648 and n-4294967296 or n end
local function u64(p) return u32(p)+u32(p+4)*4294967296 end
local function str(p) return data:sub(p+1):match('^([^%z]*)') end
local segments,types={},nil
local command=32
for _=1,u32(16) do
 if u32(command)==25 then
  local segment={va=u64(command+24),size=u64(command+32),offset=u64(command+40),filesize=u64(command+48)}
  segments[#segments+1]=segment
  for i=0,u32(command+64)-1 do
   local at=command+72+i*80
   if str(at)=='__swift5_types' then types={va=u64(at+32),size=u64(at+40),offset=u32(at+48)} end
  end
 end
 command=command+u32(command+4)
end
local function offset(va)
 for _,s in ipairs(segments) do if va>=s.va and va<s.va+s.filesize then return s.offset+va-s.va end end
 error(string.format('unmapped %x',va))
end
assert(types)
for i=0,types.size-1,4 do
 local va=types.va+i+s32(types.offset+i)
 local at=offset(va)
 local name=str(offset(va+8+s32(at+8)))
 if name:find('MissionControl') or name=='MaterialLayer' then
  print(string.format('%s descriptor=0x%x flags=0x%x accessor=0x%x',name,va,u32(at),va+12+s32(at+12)))
  if name=='MissionControlSpacesBarReveal' then
   for j=0,124,4 do print(string.format('  +%x %08x relative=0x%x',j,u32(at+j),va+j+s32(at+j))) end
  end
 end
end
