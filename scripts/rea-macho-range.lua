local R = dofile((arg[0]:match('^(.*)/') or '.') .. '/research.lua')
R.main(function()
 assert(#arg == 4, 'usage: rea-macho-range.lua IMAGE ADDRESS LENGTH OUTPUT')
 local data, address, length = R.read(arg[1]), tonumber(arg[2]), tonumber(arg[3])
 assert(address and length and address >= 0 and length > 0 and
  address == math.floor(address) and length == math.floor(length) and
  address + length <= 9007199254740991, 'invalid address or length')
 local function uint(at, bytes)
  assert(at >= 0 and at + bytes <= #data, 'Mach-O bounds')
  local value = 0
  for i = bytes - 1, 0, -1 do value = value * 256 + data:byte(at + i + 1) end
  assert(value <= 9007199254740991, 'Mach-O integer exceeds exact range')
  return value
 end
 assert(uint(0, 4) == 0xfeedfacf, 'expected thin 64-bit Mach-O')
 local at = 32
 for _ = 1, uint(16, 4) do
  local command, size = uint(at, 4), uint(at + 4, 4)
  assert(size >= 8 and at + size <= #data, 'Mach-O load command bounds')
  if command == 0x19 then
   local base, offset, count = uint(at + 24, 8), uint(at + 40, 8), uint(at + 48, 8)
   if address >= base and address + length <= base + count then
    local first = offset + address - base
    assert(first + length <= #data, 'requested segment bytes are absent')
    local bytes = data:sub(first + 1, first + length)
    R.write(arg[4], bytes)
    print('uuid=' .. R.image_uuid(arg[1]) .. ' sha256=' .. R.sha256(bytes))
    return
   end
  end
  at = at + size
 end
 error('address range is outside file-backed segments')
end)
