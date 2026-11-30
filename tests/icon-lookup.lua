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

local function find_vendor()
	local env = os.getenv("MAK4_VENDOR_DIR")
	if env ~= nil then
		if env ~= "" and env ~= "none" and os.execute("test -d '" .. env .. "/oxygen-icons'") == 0 then
			return env
		end
		return nil
	end
	if os.execute("test -d vendor/oxygen-icons") == 0 then return "vendor" end
	local p = io.popen("c=$(git rev-parse --git-common-dir 2>/dev/null) && [ -n \"$c\" ] && [ -d \"$c/../vendor/oxygen-icons\" ] && printf '%s/vendor\\n' \"$(cd \"$c/..\" && pwd)\"")
	if p then
		local l, ok = p:read("*l"), p:close()
		if (ok == true or ok == 0) and l and l ~= "" then return l end
	end
	return nil
end

local function synth_panel_svg()
	return [[<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64">
<style id="current-color-scheme" type="text/css">
.ColorScheme-Background { color: #eff0f1; }
.ColorScheme-Text { color: #232629; }
</style>
<rect id="hint-tile-center" x="0" y="0" width="4" height="4" fill="none"/>
<rect id="hint-left-margin" x="0" y="0" width="4" height="4" fill="none"/>
<rect id="hint-right-margin" x="0" y="0" width="4" height="4" fill="none"/>
<rect id="hint-top-margin" x="0" y="0" width="4" height="4" fill="none"/>
<rect id="hint-bottom-margin" x="0" y="0" width="4" height="4" fill="none"/>
<rect id="hint-left-inset" x="0" y="0" width="2" height="2" fill="none"/>
<rect id="hint-right-inset" x="0" y="0" width="2" height="2" fill="none"/>
<rect id="hint-top-inset" x="0" y="0" width="2" height="2" fill="none"/>
<rect id="hint-bottom-inset" x="0" y="0" width="2" height="2" fill="none"/>
<rect id="center" x="10" y="10" width="20" height="20" class="ColorScheme-Background" fill="currentColor"/>
<rect id="top" x="10" y="6" width="20" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="bottom" x="10" y="30" width="20" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="left" x="6" y="10" width="4" height="20" class="ColorScheme-Background" fill="currentColor"/>
<rect id="right" x="30" y="10" width="4" height="20" class="ColorScheme-Background" fill="currentColor"/>
<rect id="topleft" x="6" y="6" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="topright" x="30" y="6" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="bottomleft" x="6" y="30" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="bottomright" x="30" y="30" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="mask-center" x="40" y="10" width="20" height="20" fill="#000"/>
<rect id="mask-top" x="40" y="6" width="20" height="4" fill="#000"/>
<rect id="mask-bottom" x="40" y="30" width="20" height="4" fill="#000"/>
<rect id="mask-left" x="36" y="10" width="4" height="20" fill="#000"/>
<rect id="mask-right" x="60" y="10" width="4" height="20" fill="#000"/>
<rect id="mask-topleft" x="36" y="6" width="4" height="4" fill="#000"/>
<rect id="mask-topright" x="60" y="6" width="4" height="4" fill="#000"/>
<rect id="mask-bottomleft" x="36" y="30" width="4" height="4" fill="#000"/>
<rect id="mask-bottomright" x="60" y="30" width="4" height="4" fill="#000"/>
<rect id="shadow-top" x="10" y="38" width="20" height="6" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-bottom" x="10" y="54" width="20" height="6" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-left" x="4" y="40" width="6" height="20" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-right" x="30" y="40" width="6" height="20" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-topleft" x="4" y="38" width="6" height="6" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-topright" x="30" y="38" width="6" height="6" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-bottomleft" x="4" y="54" width="6" height="6" fill="#000" fill-opacity="0.25"/>
<rect id="shadow-bottomright" x="30" y="54" width="6" height="6" fill="#000" fill-opacity="0.25"/>
</svg>]]
end

local function synth_tasks_svg()
	return [[<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32">
<style id="current-color-scheme" type="text/css">
.ColorScheme-Background { color: #eff0f1; }
</style>
<rect id="normal-center" x="4" y="4" width="16" height="16" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-top" x="4" y="0" width="16" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-bottom" x="4" y="20" width="16" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-left" x="0" y="4" width="4" height="16" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-right" x="20" y="4" width="4" height="16" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-topleft" x="0" y="0" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-topright" x="20" y="0" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-bottomleft" x="0" y="20" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
<rect id="normal-bottomright" x="20" y="20" width="4" height="4" class="ColorScheme-Background" fill="currentColor"/>
</svg>]]
end

local function seed_synthetic_kde(data_dir, synth_base)
	local sym = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 22 22"><rect x="2" y="2" width="18" height="18" class="ColorScheme-Text" fill="currentColor"/></svg>'
	local names = { "audio-volume-high", "audio-volume-medium", "audio-volume-low", "audio-volume-muted", "network-wireless-connected-00",
		"network-wireless-connected-25", "network-wireless-connected-50", "network-wireless-connected-75", "network-wireless-connected-100",
		"network-wireless-disconnected", "network-wireless-off", "network-bluetooth", "network-bluetooth-activated", "network-bluetooth-inactive",
		"battery-missing", "media-playback-playing", "media-playback-paused", "input-keyboard", "arrow-down", "arrow-up",
		"input-keyboard-virtual-on", "kdeconnect-tray", "brightness-high", "audio-headphones", "audio-input-microphone", "juk",
		"preferences-desktop-display", "user-desktop", "user-identity" }
	for pct = 0, 100, 10 do local lvl = string.format("%03d", pct); names[#names + 1], names[#names + 2] = "battery-" .. lvl, "battery-" .. lvl .. "-charging" end

	write(data_dir .. "/icons/oxygen/index.theme",
		"[Icon Theme]\nName=Oxygen\nDirectories=22x22/status,scalable/places\n[22x22/status]\nSize=22\nType=Fixed\n[scalable/places]\nSize=48\nType=Scalable\nMinSize=16\nMaxSize=256\n")
	write(data_dir .. "/icons/oxygen/scalable/places/folder.svg", sym)
	for _, nm in ipairs(names) do
		write(data_dir .. "/icons/oxygen/22x22/status/" .. nm .. "-symbolic.svg", sym)
	end
	write(synth_base .. "/oxygen.colors", "[Colors:Window]\nForegroundNormal=230,231,232\nBackgroundNormal=0,0,0\n[Colors:Selection]\nBackgroundNormal=61,174,233\n")
	write(synth_base .. "/oxygen/colors", "[Colors:Window]\nForegroundNormal=230,231,232\nBackgroundNormal=0,0,0\n[Colors:Selection]\nBackgroundNormal=61,174,233\n")
	write(synth_base .. "/oxygen/widgets/panel-background.svg", synth_panel_svg())
	write(synth_base .. "/oxygen/widgets/tasks.svg", synth_tasks_svg())
	write(data_dir .. "/plasma/desktoptheme/oxygen/colors", "[Colors:Window]\nForegroundNormal=230,231,232\nBackgroundNormal=0,0,0\n[Colors:Selection]\nBackgroundNormal=61,174,233\n")
	write(data_dir .. "/plasma/desktoptheme/oxygen/widgets/panel-background.svg", synth_panel_svg())
	write(data_dir .. "/plasma/desktoptheme/oxygen/widgets/tasks.svg", synth_tasks_svg())
	write(data_dir .. "/plasma/desktoptheme/breeze/widgets/panel-background.svg", synth_panel_svg())
	write(data_dir .. "/plasma/desktoptheme/breeze/widgets/tasks.svg", synth_tasks_svg())
end

local vendor = find_vendor()
local data = root .. "/xdg-data"
write("xdg-data/plasma/desktoptheme/empty-marker", "")
if os.execute("test -x build/icon-export") == 0 then
	local oxy_colors, oxy_plasma, oxy_icons, vendor_env
	write("xdg-data/icons/partial/index.theme",
		"[Icon Theme]\nName=Partial\nInherits=oxygen\nDirectories=scalable/places\n[scalable/places]\nSize=48\nType=Scalable\nMinSize=16\nMaxSize=256\n")
	write("xdg-data/icons/partial/scalable/places/custom-place.svg",
		'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48"><rect width="48" height="48" fill="#123456"/></svg>')
	if vendor then
		oxy_icons = vendor .. "/oxygen-icons"
		assert(os.execute("ln -s '" .. oxy_icons .. "' '" .. data .. "/icons/oxygen'"))
		oxy_colors = vendor .. "/oxygen/color-schemes/Oxygen.colors"
		oxy_plasma = vendor .. "/oxygen/desktoptheme/oxygen"
		vendor_env = "MAK4_VENDOR_DIR='" .. vendor .. "'"
	else
		seed_synthetic_kde("xdg-data", "synth-oxy")
		oxy_icons = data .. "/icons/oxygen"
		oxy_colors = root .. "/synth-oxy/oxygen.colors"
		oxy_plasma = root .. "/synth-oxy/oxygen"
		vendor_env = "MAK4_VENDOR_DIR=''"
	end
	local rc = os.execute("MAK4_DATA_DIR='" .. data .. "' " .. vendor_env .. " ./build/icon-export icons --icons '" .. data .. "/icons/partial' --out '" .. root .. "/out-partial' places/custom-place places/folder >/dev/null")
	check(rc == 0 and io.open(root .. "/out-partial/places/folder/256.png", "rb") ~= nil,
		"icon-export partial scalable/ falls back to oxygen")

	write("xdg-data/color-schemes/CustomRed.colors",
		"[Colors:Window]\nForegroundNormal=221,34,51\nBackgroundNormal=10,20,30\n[Colors:Selection]\nBackgroundNormal=40,50,60\n")
	for _, c in ipairs({
		{"MAK4_DATA_DIR='" .. data .. "' " .. vendor_env, "--icons '" .. oxy_icons .. "' --scheme-colors '" .. data .. "/color-schemes/CustomRed.colors'", "out-cs", "text=221,34,51", nil, "icon-export --scheme-colors sets theme text color"},
		{"MAK4_DATA_DIR='" .. data .. "' " .. vendor_env, "--icons '" .. oxy_icons .. "' --plasma '" .. oxy_plasma .. "' --colors '" .. data .. "/color-schemes/CustomRed.colors'", "out-cf", "text=221,34,51", nil, "icon-export --colors overrides plasma colors"},
		{"MAK4_DATA_DIR='" .. data .. "' " .. vendor_env, "--icons '" .. oxy_icons .. "' --plasma '" .. oxy_plasma .. "'", "out-env-pl", "text=230,231,232", "background=0,0,0", "icon-export --plasma reads plasma/colors"},
		{"MAK4_DATA_DIR='" .. data .. "' " .. vendor_env .. " MAK4_COLOR_SCHEME=CustomRed", "--icons '" .. oxy_icons .. "'", "out-mak4cs", "text=221,34,51", nil, "MAK4_COLOR_SCHEME applies when plasma theme has no colors"},
	}) do
		assert(os.execute(c[1] .. " ./build/icon-export tray " .. c[2] .. " --out '" .. root .. "/" .. c[3] .. "' >/dev/null"))
		local txt = readall(root .. "/" .. c[3] .. "/colors")
		check(txt:match(c[4]) ~= nil and (not c[5] or txt:match(c[5]) ~= nil), c[6])
	end
end

if os.execute("test -x build/panel-export && test -x build/tasks-export") == 0 then
	local empty = root .. "/empty-data"
	assert(os.execute("mkdir -p '" .. empty .. "'"))
	if not vendor and not io.open(data .. "/plasma/desktoptheme/breeze/widgets/panel-background.svg", "r") then
		seed_synthetic_kde("xdg-data", "synth-oxy")
	end
	write("xdg-data/plasma/desktoptheme/comma-child/metadata.json", '{"KPlugin":{"Id":"comma-child"},"X-Plasma-FallbackTheme":"nonexistent-fb, breeze"}')
	write("xdg-data/plasma/desktoptheme/comma-child/plasmarc", "[BlurBehindEffect]\nenabled=true\n")
	write("xdg-data/color-schemes/BrightRed.colors", "[Colors:Window]\nForegroundNormal=255,0,0\nBackgroundNormal=254,1,2\n[Colors:Selection]\nBackgroundNormal=0,255,0\n")
	write("bad-style.svg", '<svg xmlns="http://www.w3.org/2000/svg"><style id="current-color-scheme">.ColorScheme-Text{color:#000;}<rect id="north-center" width="10" height="10"/></svg>')

	local vendor_env = vendor and ("MAK4_VENDOR_DIR='" .. vendor .. "' MAK4_DATA_DIR='" .. empty .. "'") or ("MAK4_VENDOR_DIR='' MAK4_DATA_DIR='" .. data .. "'")
	local comma_env = vendor and ("MAK4_VENDOR_DIR='" .. vendor .. "' MAK4_DATA_DIR='" .. data .. "'") or ("MAK4_VENDOR_DIR='' MAK4_DATA_DIR='" .. data .. "'")
	for _, tool in ipairs({"panel-export", "tasks-export"}) do
		check(os.execute(vendor_env .. " ./build/" .. tool .. " oxygen '" .. root .. "/out-ox-" .. tool .. "' >/dev/null 2>&1") == 0,
			tool .. " oxygen succeeds without being shadowed by empty data dir")
		check(os.execute(comma_env .. " MAK4_COLOR_SCHEME=BrightRed ./build/" .. tool .. " comma-child '" .. root .. "/out-comma-" .. tool .. "' >/dev/null 2>&1") == 0,
			tool .. " resolves comma-separated X-Plasma-FallbackTheme")
		if tool == "panel-export" and os.execute("test -x build/theme-frames-test") == 0 then
			check(os.execute("./build/theme-frames-test '" .. root .. "/out-comma-panel-export=254,1,2' >/dev/null 2>&1") == 0,
				"MAK4_COLOR_SCHEME overrides fallback colors when child theme has no colors")
		end
		check(os.execute("./build/" .. tool .. " '" .. root .. "/bad-style.svg' '" .. root .. "/out-bad-" .. tool .. "' '" .. data .. "/color-schemes/BrightRed.colors' >/dev/null 2>&1") ~= 0,
			tool .. " rejects unclosed current-color-scheme style without hanging")
	end
end

os.execute("rm -r '" .. root .. "'")
os.exit(failed)
