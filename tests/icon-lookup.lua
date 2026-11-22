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

-- .svgz support, whitespace in Inherits=, trailing slash, and oxygen final fallback
write("breeze-dark/index.theme", [[
[Icon Theme]
Name=Breeze Dark
Inherits = parent , hicolor
Directories=22x22/status

[22x22/status]
Size=22
Type=Fixed
]])
write("oxygen/index.theme", [[
[Icon Theme]
Name=Oxygen
Directories=22x22/status

[22x22/status]
Size=22
Type=Fixed
]])
write("oxygen/22x22/status/fallback-icon.svg")
assert(os.execute("printf '<svg xmlns=\"http://www.w3.org/2000/svg\"/>' | gzip -c > '" .. root .. "/oxygen/22x22/status/compressed-icon.svgz'"))

expect("breeze-dark battery-low-symbolic 22", "parent/22x22/status/battery-low-symbolic.svg",
	"Inherits with spaces resolves parent theme")
expect("breeze-dark fallback-icon 22", "oxygen/22x22/status/fallback-icon.svg",
	"oxygen ends the fallback chain when present")
expect("breeze-dark compressed-icon 22", "oxygen/22x22/status/compressed-icon.svgz",
	"svgz icons are resolved through fallback")
expect(root .. "/breeze-dark/ fallback-icon 22", "oxygen/22x22/status/fallback-icon.svg",
	"trailing slash on theme dir resolves sibling oxygen fallback")

-- Regression tests for svg-filter corrupt .svgz, theme-export.lua overrides & partial scalable fallback,
-- and panel-export / tasks-export oxygen shadowing + comma fallbacks + unclosed <style>.
local function check(ok, what)
	if ok then
		print("PASS: " .. what)
	else
		print("FAIL: " .. what)
		failed = 1
	end
end

if os.execute("test -x build/svg-filter") == 0 then
	-- Truncated gzip stream (header + partial body, no trailer)
	assert(os.execute("printf '\\037\\213\\010\\000\\000\\000\\000\\000\\000\\003\\163\\001\\000' > '" .. root .. "/corrupt.svgz'"))
	check(os.execute("build/svg-filter qt4 '" .. root .. "/corrupt.svgz' >/dev/null 2>&1") ~= 0,
		"svg-filter fails non-zero on truncated/corrupt svgz")
end

-- Prepare isolated MAK4_DATA_DIR for theme-export.lua, panel-export, tasks-export regression checks
local data = root .. "/xdg-data"
write("xdg-data/plasma/desktoptheme/empty-marker", "")
if os.execute("test -x build/svg-filter && test -d vendor/oxygen-icons") == 0 then
	-- 1) Partial icon theme with scalable/ still falls back through icon-lookup -> oxygen
	write("xdg-data/icons/partial/index.theme", [[
[Icon Theme]
Name=Partial
Inherits=oxygen
Directories=scalable/places

[scalable/places]
Size=48
Type=Scalable
MinSize=16
MaxSize=256
]])
	write("xdg-data/icons/partial/scalable/places/custom-place.svg",
		'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48"><rect width="48" height="48" fill="#123456"/></svg>')
	-- Symlink oxygen-icons into xdg-data/icons/oxygen for fast isolated lookup
	assert(os.execute("ln -s '" .. assert(io.popen("pwd")):read("*l") .. "/vendor/oxygen-icons' '" .. data .. "/icons/oxygen'"))
	local rc_partial = os.execute("MAK4_DATA_DIR='" .. data .. "' luajit src/theme-export.lua icons --icon-theme partial --out '" .. root .. "/out-partial' places/custom-place places/folder >/dev/null")
	check(rc_partial == 0 and io.open(root .. "/out-partial/places/folder/256.png", "rb") ~= nil,
		"theme-export.lua partial scalable/ falls back to oxygen via icon-lookup")

	-- 2) --colors and --color-scheme override oxygen/colors in theme-export.lua tray
	write("xdg-data/color-schemes/CustomRed.colors", "[Colors:Window]\nForegroundNormal=221,34,51\nBackgroundNormal=10,20,30\n[Colors:Selection]\nBackgroundNormal=40,50,60\n")
	assert(os.execute("MAK4_DATA_DIR='" .. data .. "' luajit src/theme-export.lua tray --color-scheme CustomRed --out '" .. root .. "/out-cs' >/dev/null"))
	local cf = io.open(root .. "/out-cs/colors", "r")
	local ctxt = cf and cf:read("*a") or ""
	if cf then cf:close() end
	check(ctxt:match("text=221,34,51") ~= nil, "theme-export.lua --color-scheme overrides oxygen/colors")

	assert(os.execute("MAK4_DATA_DIR='" .. data .. "' luajit src/theme-export.lua tray --colors '" .. data .. "/color-schemes/CustomRed.colors' --out '" .. root .. "/out-cf' >/dev/null"))
	local cf2 = io.open(root .. "/out-cf/colors", "r")
	local ctxt2 = cf2 and cf2:read("*a") or ""
	if cf2 then cf2:close() end
	check(ctxt2:match("text=221,34,51") ~= nil, "theme-export.lua --colors overrides oxygen/colors")

	-- 2b) Makefile THEME_ENV: COLOR_FILE env fallback must NOT override PLASMA_DIR/colors, while MAK4_COLOR_SCHEME / --colors DOES
	assert(os.execute("MAK4_DATA_DIR='" .. data .. "' COLOR_FILE=vendor/oxygen/color-schemes/Oxygen.colors PLASMA_DIR=vendor/oxygen/desktoptheme/oxygen luajit src/theme-export.lua tray --out '" .. root .. "/out-env-pl' >/dev/null"))
	local cf3 = io.open(root .. "/out-env-pl/colors", "r")
	local ctxt3 = cf3 and cf3:read("*a") or ""
	if cf3 then cf3:close() end
	check(ctxt3:match("text=230,231,232") ~= nil and ctxt3:match("background=0,0,0") ~= nil,
		"COLOR_FILE env fallback does not override PLASMA_DIR/colors")

	assert(os.execute("MAK4_DATA_DIR='" .. data .. "' MAK4_COLOR_SCHEME=CustomRed COLOR_FILE=vendor/oxygen/color-schemes/Oxygen.colors PLASMA_DIR=vendor/oxygen/desktoptheme/oxygen luajit src/theme-export.lua tray --out '" .. root .. "/out-mak4cs' >/dev/null"))
	local cf4 = io.open(root .. "/out-mak4cs/colors", "r")
	local ctxt4 = cf4 and cf4:read("*a") or ""
	if cf4 then cf4:close() end
	check(ctxt4:match("text=221,34,51") ~= nil,
		"MAK4_COLOR_SCHEME overrides PLASMA_DIR/colors")
end

if os.execute("test -x build/panel-export && test -x build/tasks-export") == 0 then
	-- 3) Empty MAK4_DATA_DIR: panel-export oxygen & tasks-export oxygen must not be shadowed by vendor/libplasma/src/desktoptheme/oxygen
	local empty_data = root .. "/empty-data"
	assert(os.execute("mkdir -p '" .. empty_data .. "'"))
	check(os.execute("QT_QPA_PLATFORM=offscreen MAK4_DATA_DIR='" .. empty_data .. "' ./build/panel-export oxygen '" .. root .. "/out-ox-panel' >/dev/null 2>&1") == 0,
		"panel-export oxygen succeeds with empty MAK4_DATA_DIR (not shadowed by libplasma stub)")
	check(os.execute("QT_QPA_PLATFORM=offscreen MAK4_DATA_DIR='" .. empty_data .. "' ./build/tasks-export oxygen '" .. root .. "/out-ox-tasks' >/dev/null 2>&1") == 0,
		"tasks-export oxygen succeeds with empty MAK4_DATA_DIR (not shadowed by libplasma stub)")

	-- 4) Comma-separated X-Plasma-FallbackTheme & MAK4_COLOR_SCHEME precedence over fallback oxygen/colors
	write("xdg-data/plasma/desktoptheme/comma-child/metadata.json", '{"KPlugin":{"Id":"comma-child"},"X-Plasma-FallbackTheme":"nonexistent-fb, breeze"}')
	write("xdg-data/plasma/desktoptheme/comma-child/plasmarc", "[BlurBehindEffect]\nenabled=true\n")
	write("xdg-data/color-schemes/BrightRed.colors", "[Colors:Window]\nForegroundNormal=255,0,0\nBackgroundNormal=254,1,2\n[Colors:Selection]\nBackgroundNormal=0,255,0\n")
	check(os.execute("QT_QPA_PLATFORM=offscreen MAK4_DATA_DIR='" .. data .. "' MAK4_COLOR_SCHEME=BrightRed ./build/panel-export comma-child '" .. root .. "/out-comma-panel' >/dev/null 2>&1") == 0,
		"panel-export resolves comma-separated X-Plasma-FallbackTheme")
	check(os.execute("QT_QPA_PLATFORM=offscreen MAK4_DATA_DIR='" .. data .. "' MAK4_COLOR_SCHEME=BrightRed ./build/tasks-export comma-child '" .. root .. "/out-comma-tasks' >/dev/null 2>&1") == 0,
		"tasks-export resolves comma-separated X-Plasma-FallbackTheme")
	if os.execute("test -x build/theme-frames-test") == 0 then
		check(os.execute("./build/theme-frames-test '" .. root .. "/out-comma-panel=254,1,2' >/dev/null 2>&1") == 0,
			"MAK4_COLOR_SCHEME overrides fallback oxygen/colors when child theme has no colors")
	end

	-- 5) Unclosed <style id="current-color-scheme"> must exit non-zero cleanly without hanging
	write("bad-style.svg", '<svg xmlns="http://www.w3.org/2000/svg"><style id="current-color-scheme">.ColorScheme-Text{color:#000;}<rect id="north-center" width="10" height="10"/></svg>')
	check(os.execute("QT_QPA_PLATFORM=offscreen ./build/panel-export '" .. root .. "/bad-style.svg' '" .. root .. "/out-bad1' '" .. data .. "/color-schemes/BrightRed.colors' >/dev/null 2>&1") ~= 0,
		"panel-export rejects unclosed current-color-scheme style without hanging")
	check(os.execute("QT_QPA_PLATFORM=offscreen ./build/tasks-export '" .. root .. "/bad-style.svg' '" .. root .. "/out-bad2' '" .. data .. "/color-schemes/BrightRed.colors' >/dev/null 2>&1") ~= 0,
		"tasks-export rejects unclosed current-color-scheme style without hanging")
end

os.execute("rm -r '" .. root .. "'")
os.exit(failed)
