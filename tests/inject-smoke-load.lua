package.path = arg[1] .. '/src/?.lua;' .. package.path
local runtime = require('runtime')
runtime.setup(arg[1], arg[2])
local options = {pid = tonumber(arg[3]), dylib = arg[1] .. '/build/dock-background.dylib'}
os.exit(runtime.load({'native-test'}, '0', options) and 0 or 1)
