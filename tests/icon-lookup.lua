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

local function readall(path)
	local f = io.open(path, "r")
	if not f then return "" end
	local s = f:read("*a") or ""
	f:close()
	return s
end

local failed = 0
local function check(ok, what)
	if ok then print("PASS: " .. what)
	else print("FAIL: " .. what); failed = 1 end
end

local function expect(args, want, what)
	local p = assert(io.popen(tool .. " -d '" .. root .. "' " .. args .. " 2>/dev/null"))
	local got = p:read("*l")
	p:close()
	got = got and got:sub(#root + 2) or nil
	check(got == want, what .. (got == want and "" or (": got " .. tostring(got))))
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
write("parent/index.theme", "[Icon Theme]\nName=Parent\nDirectories=22x22/status\n[22x22/status]\nSize=22\nType=Fixed\n")
write("hicolor/index.theme", "[Icon Theme]\nName=Hicolor\nDirectories=48x48/apps\n[48x48/apps]\nSize=48\nType=Fixed\n")
for _, f in ipairs({
	"child/16x16/apps/editor.png", "child/32x32/apps/editor.png", "child/scalable/apps/editor.svg",
	"child/22x22@2/apps/editor.png", "parent/22x22/status/battery-low-symbolic.svg",
	"parent/22x22/status/battery.png", "hicolor/48x48/apps/viewer.png"
}) do write(f) end

for _, c in ipairs({
	{"child editor 16", "child/16x16/apps/editor.png", "fixed size matches exactly"},
	{"child editor 33", "child/32x32/apps/editor.png", "threshold covers nearby sizes"},
	{"child editor 128", "child/scalable/apps/editor.svg", "scalable range matches"},
	{"child editor 20", "child/16x16/apps/editor.png", "closest size without a match"},
	{"-s 2 child editor 22", "child/22x22@2/apps/editor.png", "scaled directory for 2x"},
	{"child battery-low-symbolic 22", "parent/22x22/status/battery-low-symbolic.svg", "inherited theme supplies a symbolic icon"},
	{"child battery-critical-symbolic 22", "parent/22x22/status/battery.png", "symbolic name falls back to regular names by dash parts"},
	{"child viewer 48", "hicolor/48x48/apps/viewer.png", "hicolor ends every chain"},
	{"child missing 22", nil, "unknown names fail"},
	{root .. "/child editor 16", "child/16x16/apps/editor.png", "theme given as a directory"},
}) do expect(c[1], c[2], c[3]) end

write("breeze-dark/index.theme", "[Icon Theme]\nName=Breeze Dark\nInherits = parent , hicolor\nDirectories=22x22/status\n[22x22/status]\nSize=22\nType=Fixed\n")
write("oxygen/index.theme", "[Icon Theme]\nName=Oxygen\nDirectories=22x22/status\n[22x22/status]\nSize=22\nType=Fixed\n")
write("oxygen/22x22/status/fallback-icon.svg")
assert(os.execute("printf '<svg xmlns=\"http://www.w3.org/2000/svg\"/>' | gzip -c > '" .. root .. "/oxygen/22x22/status/compressed-icon.svgz'"))

for _, c in ipairs({
	{"breeze-dark battery-low-symbolic 22", "parent/22x22/status/battery-low-symbolic.svg", "Inherits with spaces resolves parent theme"},
	{"breeze-dark fallback-icon 22", "oxygen/22x22/status/fallback-icon.svg", "oxygen ends the fallback chain when present"},
	{"breeze-dark compressed-icon 22", "oxygen/22x22/status/compressed-icon.svgz", "svgz icons are resolved through fallback"},
	{root .. "/breeze-dark/ fallback-icon 22", "oxygen/22x22/status/fallback-icon.svg", "trailing slash on theme dir resolves sibling oxygen fallback"},
}) do expect(c[1], c[2], c[3]) end

if os.execute("test -x build/svg-filter") == 0 then
	assert(os.execute("printf '\\037\\213\\010\\000\\000\\000\\000\\000\\000\\003\\163\\001\\000' > '" .. root .. "/corrupt.svgz'"))
	check(os.execute("build/svg-filter qt4 '" .. root .. "/corrupt.svgz' >/dev/null 2>&1") ~= 0,
		"svg-filter fails non-zero on truncated/corrupt svgz")
end

local data = root .. "/xdg-data"
write("xdg-data/plasma/desktoptheme/empty-marker", "")
if os.execute("test -x build/svg-filter && test -d vendor/oxygen-icons") == 0 then
	write("xdg-data/icons/partial/index.theme",
		"[Icon Theme]\nName=Partial\nInherits=oxygen\nDirectories=scalable/places\n[scalable/places]\nSize=48\nType=Scalable\nMinSize=16\nMaxSize=256\n")
	write("xdg-data/icons/partial/scalable/places/custom-place.svg",
		'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48"><rect width="48" height="48" fill="#123456"/></svg>')
	assert(os.execute("ln -s '" .. assert(io.popen("pwd")):read("*l") .. "/vendor/oxygen-icons' '" .. data .. "/icons/oxygen'"))
	local rc = os.execute("MAK4_DATA_DIR='" .. data .. "' luajit src/theme-export.lua icons --icon-theme partial --out '" .. root .. "/out-partial' places/custom-place places/folder >/dev/null")
	check(rc == 0 and io.open(root .. "/out-partial/places/folder/256.png", "rb") ~= nil,
		"theme-export.lua partial scalable/ falls back to oxygen via icon-lookup")

	write("xdg-data/color-schemes/CustomRed.colors",
		"[Colors:Window]\nForegroundNormal=221,34,51\nBackgroundNormal=10,20,30\n[Colors:Selection]\nBackgroundNormal=40,50,60\n")
	for _, c in ipairs({
		{"MAK4_DATA_DIR='" .. data .. "'", "--color-scheme CustomRed", "out-cs", "text=221,34,51", nil, "theme-export.lua --color-scheme overrides oxygen/colors"},
		{"MAK4_DATA_DIR='" .. data .. "'", "--colors '" .. data .. "/color-schemes/CustomRed.colors'", "out-cf", "text=221,34,51", nil, "theme-export.lua --colors overrides oxygen/colors"},
		{"MAK4_DATA_DIR='" .. data .. "' COLOR_FILE=vendor/oxygen/color-schemes/Oxygen.colors PLASMA_DIR=vendor/oxygen/desktoptheme/oxygen", "", "out-env-pl", "text=230,231,232", "background=0,0,0", "COLOR_FILE env fallback does not override PLASMA_DIR/colors"},
		{"MAK4_DATA_DIR='" .. data .. "' MAK4_COLOR_SCHEME=CustomRed COLOR_FILE=vendor/oxygen/color-schemes/Oxygen.colors PLASMA_DIR=vendor/oxygen/desktoptheme/oxygen", "", "out-mak4cs", "text=221,34,51", nil, "MAK4_COLOR_SCHEME overrides PLASMA_DIR/colors"},
	}) do
		assert(os.execute(c[1] .. " luajit src/theme-export.lua tray " .. c[2] .. " --out '" .. root .. "/" .. c[3] .. "' >/dev/null"))
		local txt = readall(root .. "/" .. c[3] .. "/colors")
		check(txt:match(c[4]) ~= nil and (not c[5] or txt:match(c[5]) ~= nil), c[6])
	end
end

if os.execute("test -x build/panel-export && test -x build/tasks-export") == 0 then
	local empty = root .. "/empty-data"
	assert(os.execute("mkdir -p '" .. empty .. "'"))
	write("xdg-data/plasma/desktoptheme/comma-child/metadata.json", '{"KPlugin":{"Id":"comma-child"},"X-Plasma-FallbackTheme":"nonexistent-fb, breeze"}')
	write("xdg-data/plasma/desktoptheme/comma-child/plasmarc", "[BlurBehindEffect]\nenabled=true\n")
	write("xdg-data/color-schemes/BrightRed.colors", "[Colors:Window]\nForegroundNormal=255,0,0\nBackgroundNormal=254,1,2\n[Colors:Selection]\nBackgroundNormal=0,255,0\n")
	write("bad-style.svg", '<svg xmlns="http://www.w3.org/2000/svg"><style id="current-color-scheme">.ColorScheme-Text{color:#000;}<rect id="north-center" width="10" height="10"/></svg>')

	for _, tool in ipairs({"panel-export", "tasks-export"}) do
		check(os.execute("QT_QPA_PLATFORM=offscreen MAK4_DATA_DIR='" .. empty .. "' ./build/" .. tool .. " oxygen '" .. root .. "/out-ox-" .. tool .. "' >/dev/null 2>&1") == 0,
			tool .. " oxygen succeeds with empty MAK4_DATA_DIR (not shadowed by libplasma stub)")
		check(os.execute("QT_QPA_PLATFORM=offscreen MAK4_DATA_DIR='" .. data .. "' MAK4_COLOR_SCHEME=BrightRed ./build/" .. tool .. " comma-child '" .. root .. "/out-comma-" .. tool .. "' >/dev/null 2>&1") == 0,
			tool .. " resolves comma-separated X-Plasma-FallbackTheme")
		if tool == "panel-export" and os.execute("test -x build/theme-frames-test") == 0 then
			check(os.execute("./build/theme-frames-test '" .. root .. "/out-comma-panel-export=254,1,2' >/dev/null 2>&1") == 0,
				"MAK4_COLOR_SCHEME overrides fallback oxygen/colors when child theme has no colors")
		end
		check(os.execute("QT_QPA_PLATFORM=offscreen ./build/" .. tool .. " '" .. root .. "/bad-style.svg' '" .. root .. "/out-bad-" .. tool .. "' '" .. data .. "/color-schemes/BrightRed.colors' >/dev/null 2>&1") ~= 0,
			tool .. " rejects unclosed current-color-scheme style without hanging")
	end
end

os.execute("rm -r '" .. root .. "'")
os.exit(failed)
