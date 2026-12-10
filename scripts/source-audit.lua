local proc = dofile((debug.getinfo(1, 'S').source:sub(2):match('^(.*)/') or '.') .. '/proc.lua')
local files, text, lines = {}, {}, {}
local extensions = {c=true, h=true, m=true, lua=true, S=true}
local total, codefiles = 0, 0
local list = proc.capture({'git', 'ls-files', 'src'})
for path in list:gmatch('[^\n]+') do
 local f = assert(io.open(path, 'rb'))
 local data = f:read('*a'); f:close()
 files[#files + 1], text[path] = path, data
 local _, count = data:gsub('\n', '')
 lines[path] = count + (#data > 0 and data:sub(-1) ~= '\n' and 1 or 0)
 local extension = path:match('%.([^./]+)$')
 if extensions[extension or ''] or not path:match('[^/]+%.[^/]+$') then
  total, codefiles = total + lines[path], codefiles + 1
 end
end
print('Production code lines:', total, 'files:', codefiles)
local groups = {}
for _, path in ipairs(files) do
 local data = text[path]:gsub('/%*.-%*/', ' '):gsub('//[^\n]*', ' ')
 -- Compare consecutive nonempty source lines after removing indentation.
 local rows = {}
 for row in data:gmatch('[^\n]+') do
  row = row:match('^%s*(.-)%s*$')
  if row ~= '' then rows[#rows + 1] = row end
 end
 for i = 1, #rows - 7 do
  local key = table.concat(rows, '\n', i, i + 7)
  if #key > 100 then
   local group = groups[key] or {}; groups[key] = group
   group[path] = true
  end
 end
end
local pairscores = {}
for _, group in pairs(groups) do
 local names = {}; for path in pairs(group) do names[#names + 1] = path end
 table.sort(names)
 for i = 1, #names do for j = i + 1, #names do
  local key = names[i] .. ' ' .. names[j]
  pairscores[key] = (pairscores[key] or 0) + 1
 end end
end
local ranked = {}; for pair, score in pairs(pairscores) do ranked[#ranked + 1] = {pair, score} end
table.sort(ranked, function(a,b)
 if a[2] == b[2] then return a[1] < b[1] end
 return a[2] > b[2]
end)
for i = 1, math.min(50, #ranked) do print(ranked[i][2], ranked[i][1]) end
local db = assert(io.open('build/probe/production-make.db')):read('*a')
local rules = {}
for row in db:gmatch('[^\n]+') do
 local target, rest = row:match('^([^#%s][^:]*):%s*(.*)$')
 if target and not target:find('=',1,true) then
  local deps = rules[target] or {}; rules[target] = deps
  for dep in rest:gmatch('%S+') do deps[#deps + 1] = dep end
 end
end
local used = {}
local function visit(path)
 if used[path] then return end; used[path] = true
 for _, dep in ipairs(rules[path] or {}) do visit(dep) end
end
visit('production')
print('\nSource prerequisites outside production closure:')
for _, path in ipairs(files) do
 if not used[path] and not path:match('%.h[p]*$') then print(lines[path], path) end
end
