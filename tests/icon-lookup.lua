-- Freedesktop icon lookup over disposable fixture themes.
local tool = arg[1] or "build/icon-lookup"
local root = os.tmpname()
os.remove(root)

local function write(path, text)
	assert(os.execute("mkdir -p '" .. (root .. "/" .. path):match("(.*)/") .. "'"))
	local f = assert(io.open(root .. "/" .. path, "w"))
	f:write(text or "")
	f:close()
end

write("child/index.theme", [[
[Icon Theme]
Name=Child
Inherits=parent
Directories=16x16/apps,32x32/apps,scalable/apps,22x22@2/apps

[16x16/apps]
Size=16
Type=Fixed

[32x32/apps]
Size=32
Type=Threshold

[scalable/apps]
Size=48
Type=Scalable
MinSize=40
MaxSize=256

[22x22@2/apps]
Size=22
Scale=2
Type=Fixed
]])
write("parent/index.theme", [[
[Icon Theme]
Name=Parent
Directories=22x22/status

[22x22/status]
Size=22
Type=Fixed
]])
write("hicolor/index.theme", [[
[Icon Theme]
Name=Hicolor
Directories=48x48/apps

[48x48/apps]
Size=48
Type=Fixed
]])
write("child/16x16/apps/editor.png")
write("child/32x32/apps/editor.png")
write("child/scalable/apps/editor.svg")
write("child/22x22@2/apps/editor.png")
write("parent/22x22/status/battery-low-symbolic.svg")
write("parent/22x22/status/battery.png")
write("hicolor/48x48/apps/viewer.png")

local failed = 0
local function expect(args, want, what)
	local p = assert(io.popen(tool .. " -d '" .. root .. "' " .. args .. " 2>/dev/null"))
	local got = p:read("*l")
	p:close()
	got = got and got:sub(#root + 2) or nil
	if got == want then
		print("PASS: " .. what)
	else
		print("FAIL: " .. what .. ": got " .. tostring(got))
		failed = 1
	end
end

expect("child editor 16", "child/16x16/apps/editor.png", "fixed size matches exactly")
expect("child editor 33", "child/32x32/apps/editor.png", "threshold covers nearby sizes")
expect("child editor 128", "child/scalable/apps/editor.svg", "scalable range matches")
expect("child editor 20", "child/16x16/apps/editor.png", "closest size without a match")
expect("-s 2 child editor 22", "child/22x22@2/apps/editor.png", "scaled directory for 2x")
expect("child battery-low-symbolic 22", "parent/22x22/status/battery-low-symbolic.svg",
	"inherited theme supplies a symbolic icon")
expect("child battery-critical-symbolic 22", "parent/22x22/status/battery.png",
	"symbolic name falls back to regular names by dash parts")
expect("child viewer 48", "hicolor/48x48/apps/viewer.png", "hicolor ends every chain")
expect("child missing 22", nil, "unknown names fail")
expect(root .. "/child editor 16", "child/16x16/apps/editor.png", "theme given as a directory")

os.execute("rm -r '" .. root .. "'")
os.exit(failed)
